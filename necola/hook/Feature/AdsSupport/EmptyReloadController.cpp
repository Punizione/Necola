#include "EmptyReloadController.h"

#include "AdsSupport.h"
#include "../ViewModelAddon/ViewModelAddonManager.h"
#include "../../Vars.h"

#include <array>
#include <spdlog/spdlog.h>

namespace F {
namespace {

void AppendUnique(std::array<int, 6>& activities, int& count, int activity) {
    if (activity == -1) return;
    for (int index = 0; index < count; ++index) {
        if (activities[index] == activity) return;
    }
    if (count < static_cast<int>(activities.size())) {
        activities[count++] = activity;
    }
}

} // namespace

float EmptyReloadController::Now() {
    return I::GlobalVars ? I::GlobalVars->realtime : 0.0f;
}

int EmptyReloadController::NormalizeWeaponId(C_TerrorWeapon* weapon) {
    if (!weapon) return -1;
    int weaponId = weapon->GetWeaponID();
    if (weaponId == WEAPON_PISTOL && weapon->IsDualWielding()) {
        weaponId = NECOLA_WEAPON_PISTOL_DUAL;
    }
    return weaponId;
}

bool EmptyReloadController::IsEligibleWeapon(int weaponId) {
    switch (weaponId) {
        case NECOLA_WEAPON_PISTOL:
        case NECOLA_WEAPON_PISTOL_DUAL:
        case NECOLA_WEAPON_DEAGLE:
        case NECOLA_WEAPON_UZI:
        case NECOLA_WEAPON_MAC10:
        case NECOLA_WEAPON_MP5:
        case NECOLA_WEAPON_M16A1:
        case NECOLA_WEAPON_SCAR:
        case NECOLA_WEAPON_AK47:
        case NECOLA_WEAPON_SSG552:
        case NECOLA_WEAPON_HUNTING_RIFLE:
        case NECOLA_WEAPON_MILITARY_SNIPER:
        case NECOLA_WEAPON_SCOUT:
        case NECOLA_WEAPON_AWP:
        case NECOLA_WEAPON_M60:
        case NECOLA_WEAPON_GRENADE_LAUNCHER:
            return true;
        default:
            return false;
    }
}

bool EmptyReloadController::IsSupportedSourceActivity(int activity) {
    return activity == ACT_VM_RELOAD_LAYER
        || activity == ACT_VM_RELOAD_SNIPER_LAYER;
}

int EmptyReloadController::NormalEmptyActivity(int sourceActivity) {
    return sourceActivity == ACT_VM_RELOAD_SNIPER_LAYER
        ? ACT_VM_RELOAD_EMPTY_SNIPER_LAYER
        : ACT_VM_RELOAD_EMPTY_LAYER;
}

int EmptyReloadController::AdsReloadActivity(int adsLevel, bool empty) {
    switch (adsLevel) {
        case AdsSupport::ADS_LEVEL1:
            return empty ? ACT_PRIMARY_VM_RELOAD_EMPTY : ACT_PRIMARY_VM_RELOAD;
        case AdsSupport::ADS_LEVEL2:
            return empty ? ACT_SECONDARY_VM_RELOAD_EMPTY : ACT_SECONDARY_VM_RELOAD;
        case AdsSupport::ADS_LEVEL3:
            return empty ? ACT_TERTIARY_VM_RELOAD_EMPTY : ACT_TERTIARY_VM_RELOAD;
        case AdsSupport::ADS_LEVEL4:
            return empty ? ACT_FOURTH_VM_RELOAD_EMPTY : ACT_FOURTH_VM_RELOAD;
        default:
            return -1;
    }
}

int EmptyReloadController::MixedReloadActivity(int adsLevel, bool empty) {
    switch (adsLevel) {
        case AdsSupport::ADS_NONE:
            return empty ? MIXED_ACT_VM_RELOAD_EMPTY : MIXED_ACT_VM_RELOAD;
        case AdsSupport::ADS_LEVEL1:
            return empty ? MIXED_ACT_PRIMARY_VM_RELOAD_EMPTY
                         : MIXED_ACT_PRIMARY_VM_RELOAD;
        case AdsSupport::ADS_LEVEL2:
            return empty ? MIXED_ACT_SECONDARY_VM_RELOAD_EMPTY
                         : MIXED_ACT_SECONDARY_VM_RELOAD;
        case AdsSupport::ADS_LEVEL3:
            return empty ? MIXED_ACT_TERTIARY_VM_RELOAD_EMPTY
                         : MIXED_ACT_TERTIARY_VM_RELOAD;
        case AdsSupport::ADS_LEVEL4:
            return empty ? MIXED_ACT_FOURTH_VM_RELOAD_EMPTY
                         : MIXED_ACT_FOURTH_VM_RELOAD;
        default:
            return -1;
    }
}

void EmptyReloadController::ClearSnapshot() {
    m_snapshot = ReloadInputSnapshot{};
}

void EmptyReloadController::ClearDecision() {
    m_decision = ReloadDecision{};
}

void EmptyReloadController::Clear(const char* reason) {
    const bool hadState = m_snapshot.active || m_decision.active;
    ClearSnapshot();
    ClearDecision();
    if (hadState && G::Vars.adsLog && reason && reason[0]) {
        spdlog::info("[ADS EmptyReload] clear reason={}", reason);
    }
}

void EmptyReloadController::OnReloadPressed() {
    Clear("new_reload_press");
    if (!G::Vars.adsEmptyReload || !I::EngineClient || !I::ClientEntityList
        || !I::GlobalVars || !I::EngineClient->IsConnected()
        || !I::EngineClient->IsInGame()) {
        return;
    }

    auto* localEntity = I::ClientEntityList->GetClientEntity(
        I::EngineClient->GetLocalPlayer());
    C_TerrorPlayer* local = localEntity
        ? localEntity->As<C_TerrorPlayer*>() : nullptr;
    C_BaseEntity* weaponEntity = local && !local->deadflag()
        ? local->GetActiveWeapon() : nullptr;
    C_BaseEntity* viewModelEntity = local && !local->deadflag()
        ? local->m_hViewModel().Get() : nullptr;
    C_TerrorWeapon* weapon = weaponEntity
        ? weaponEntity->As<C_TerrorWeapon*>() : nullptr;
    C_BaseViewModel* viewModel = viewModelEntity
        ? viewModelEntity->As<C_BaseViewModel*>() : nullptr;
    const int weaponId = NormalizeWeaponId(weapon);
    if (!weapon || !viewModel || !IsEligibleWeapon(weaponId)
        || AdsMgr.IsModeCSession()) return;

    ViewModelScopeAddonPose modeCPose;
    if (ViewModelAddonMgr.TryGetCurrentScopeAddonPose(
            viewModel, weapon, modeCPose)) return;

    m_snapshot.active = true;
    m_snapshot.weaponEntIndex = weapon->entindex();
    m_snapshot.weaponId = weaponId;
    m_snapshot.clip = weapon->m_iClip1();
    m_snapshot.expiresAt = Now() + DECISION_TIMEOUT;
    if (G::Vars.adsLog) {
        spdlog::info("[ADS EmptyReload] input weapon={} ent={} clip={} expires={}",
            weaponId, weapon->entindex(), m_snapshot.clip,
            m_snapshot.expiresAt);
    }
}

bool EmptyReloadController::DecisionMatches(C_BaseViewModel* viewModel,
        C_TerrorWeapon* weapon, int sourceActivity) const {
    if (!m_decision.active || !viewModel || !weapon || !I::GlobalVars
        || Now() >= m_decision.expiresAt) {
        return false;
    }
    return m_decision.weaponEntIndex == weapon->entindex()
        && m_decision.weaponId == NormalizeWeaponId(weapon)
        && m_decision.sourceActivity == sourceActivity
        && m_decision.viewModelModelIndex == viewModel->m_nModelIndex();
}

void EmptyReloadController::ObserveActivity(C_TerrorWeapon* weapon,
        int activity) {
    if (!m_decision.active) return;
    if (!weapon || !I::GlobalVars || Now() >= m_decision.expiresAt
        || weapon->entindex() != m_decision.weaponEntIndex
        || NormalizeWeaponId(weapon) != m_decision.weaponId) {
        ClearDecision();
        return;
    }
    if (activity != m_decision.sourceActivity
        && activity != m_decision.selectedActivity) {
        ClearDecision();
    }
}

bool EmptyReloadController::TryResolve(C_BaseViewModel* viewModel,
        C_TerrorWeapon* weapon, int sourceActivity,
        EmptyReloadChoice& choice) {
    choice = EmptyReloadChoice{};
    if (!G::Vars.adsEmptyReload || !viewModel || !weapon || !I::GlobalVars
        || !IsSupportedSourceActivity(sourceActivity)) {
        return false;
    }

    const int weaponId = NormalizeWeaponId(weapon);
    if (!IsEligibleWeapon(weaponId)) return false;
    if (AdsMgr.IsModeCSession()) {
        Clear("mode_c_session");
        return false;
    }

    ViewModelScopeAddonPose modeCPose;
    if (ViewModelAddonMgr.TryGetCurrentScopeAddonPose(
            viewModel, weapon, modeCPose)) {
        Clear("mode_c_ready_pose");
        return false;
    }

    if (DecisionMatches(viewModel, weapon, sourceActivity)) {
        choice.sourceActivity = m_decision.sourceActivity;
        choice.selectedActivity = m_decision.selectedActivity;
        choice.selectedSequence = m_decision.selectedSequence;
        if (G::Vars.adsLog) {
            spdlog::info("[ADS EmptyReload] reuse sourceAct={} selectedAct={} seq={}",
                choice.sourceActivity, choice.selectedActivity,
                choice.selectedSequence);
        }
        return true;
    }
    ClearDecision();

    bool empty = false;
    const bool snapshotMatches = m_snapshot.active
        && Now() < m_snapshot.expiresAt
        && m_snapshot.weaponEntIndex == weapon->entindex()
        && m_snapshot.weaponId == weaponId;
    if (snapshotMatches) {
        empty = m_snapshot.clip == 0;
        if (!empty) return false;
        ClearSnapshot();
    } else {
        if (m_snapshot.active && Now() >= m_snapshot.expiresAt) {
            ClearSnapshot();
        }
        empty = weapon->m_iClip1() == 0;
        if (empty && G::Vars.adsLog) {
            spdlog::info("[ADS EmptyReload] automatic weapon={} ent={}",
                weaponId, weapon->entindex());
        }
    }
    if (!empty) return false;

    std::array<int, 6> candidates{};
    int candidateCount = 0;
    const int adsLevel = AdsMgr.GetAdsLevel();
    const bool mixed = AdsMgr.IsMixedActive();
    const int normalEmpty = NormalEmptyActivity(sourceActivity);
    const int adsEmpty = AdsReloadActivity(adsLevel, true);
    const int adsReload = AdsReloadActivity(adsLevel, false);
    const int mixedEmpty = MixedReloadActivity(adsLevel, true);
    const int mixedReload = MixedReloadActivity(adsLevel, false);

    if (mixed && adsLevel != AdsSupport::ADS_NONE) {
        AppendUnique(candidates, candidateCount, mixedEmpty);
        AppendUnique(candidates, candidateCount, adsEmpty);
        AppendUnique(candidates, candidateCount, normalEmpty);
        AppendUnique(candidates, candidateCount, mixedReload);
        AppendUnique(candidates, candidateCount, adsReload);
        AppendUnique(candidates, candidateCount, sourceActivity);
    } else if (mixed) {
        AppendUnique(candidates, candidateCount, mixedEmpty);
        AppendUnique(candidates, candidateCount, normalEmpty);
        AppendUnique(candidates, candidateCount, mixedReload);
        AppendUnique(candidates, candidateCount, sourceActivity);
    } else if (adsLevel != AdsSupport::ADS_NONE) {
        AppendUnique(candidates, candidateCount, adsEmpty);
        AppendUnique(candidates, candidateCount, normalEmpty);
        AppendUnique(candidates, candidateCount, adsReload);
        AppendUnique(candidates, candidateCount, sourceActivity);
    } else {
        AppendUnique(candidates, candidateCount, normalEmpty);
        AppendUnique(candidates, candidateCount, sourceActivity);
    }

    C_BaseAnimating* animating = viewModel->GetBaseAnimating();
    if (!animating) return false;
    for (int index = 0; index < candidateCount; ++index) {
        const int selectedActivity = candidates[index];
        const int selectedSequence = AdsSupport::LookupRandomSequenceForActivity(
            animating, selectedActivity);
        if (selectedSequence == -1) continue;

        m_decision.active = true;
        m_decision.weaponEntIndex = weapon->entindex();
        m_decision.weaponId = weaponId;
        m_decision.sourceActivity = sourceActivity;
        m_decision.selectedActivity = selectedActivity;
        m_decision.selectedSequence = selectedSequence;
        m_decision.viewModelModelIndex = viewModel->m_nModelIndex();
        m_decision.expiresAt = Now() + DECISION_TIMEOUT;
        m_decision.appliedFrame = -1;

        choice.sourceActivity = sourceActivity;
        choice.selectedActivity = selectedActivity;
        choice.selectedSequence = selectedSequence;
        if (G::Vars.adsLog) {
            spdlog::info("[ADS EmptyReload] decision weapon={} ent={} sourceAct={} selectedAct={} seq={}",
                weaponId, weapon->entindex(), sourceActivity,
                selectedActivity, selectedSequence);
        }
        return true;
    }

    if (G::Vars.adsLog) {
        spdlog::info("[ADS EmptyReload] no candidate weapon={} ent={} sourceAct={}",
            weaponId, weapon->entindex(), sourceActivity);
    }
    return false;
}

bool EmptyReloadController::TryReuseDecision(C_BaseViewModel* viewModel,
        C_TerrorWeapon* weapon, int observedActivity,
        bool allowUnappliedParityReuse, EmptyReloadChoice& choice) {
    choice = EmptyReloadChoice{};
    if (!G::Vars.adsEmptyReload || !m_decision.active
        || !viewModel || !weapon || !I::GlobalVars
        || !IsEligibleWeapon(NormalizeWeaponId(weapon))
        || !DecisionMatches(viewModel, weapon, m_decision.sourceActivity)) {
        return false;
    }

    if (AdsMgr.IsModeCSession()) {
        Clear("mode_c_session_reuse");
        return false;
    }

    ViewModelScopeAddonPose modeCPose;
    if (ViewModelAddonMgr.TryGetCurrentScopeAddonPose(
            viewModel, weapon, modeCPose)) {
        Clear("mode_c_ready_pose_reuse");
        return false;
    }

    const bool observedMatches = observedActivity == m_decision.sourceActivity
        || observedActivity == m_decision.selectedActivity;
    const bool sameParityBatch = allowUnappliedParityReuse
        && (m_decision.appliedFrame == -1
            || m_decision.appliedFrame == I::GlobalVars->framecount);
    if (!observedMatches && !sameParityBatch) {
        Clear("network_activity_mismatch");
        return false;
    }

    choice.sourceActivity = m_decision.sourceActivity;
    choice.selectedActivity = m_decision.selectedActivity;
    choice.selectedSequence = m_decision.selectedSequence;
    return true;
}

bool EmptyReloadController::WasLayerAppliedThisFrame(
        C_BaseViewModel* viewModel, C_TerrorWeapon* weapon,
        int sourceActivity) const {
    return DecisionMatches(viewModel, weapon, sourceActivity)
        && I::GlobalVars
        && m_decision.appliedFrame == I::GlobalVars->framecount;
}

void EmptyReloadController::MarkLayerApplied(C_BaseViewModel* viewModel,
        C_TerrorWeapon* weapon, int sourceActivity) {
    if (DecisionMatches(viewModel, weapon, sourceActivity) && I::GlobalVars) {
        m_decision.appliedFrame = I::GlobalVars->framecount;
    }
}

} // namespace F
