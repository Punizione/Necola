#pragma once
#include "../../../sdk/SDK.h"
#include "../ViewModelAddon/ViewModelAddonManager.h"

#include <vector>

namespace F {

class AdsSupport {
public:
    enum AdsState {
        ADS_NONE = 0,
        ADS_LEVEL1 = 1,
        ADS_LEVEL2 = 2,
        ADS_LEVEL3 = 3,
        ADS_LEVEL4 = 4
    };

    enum class AdsRuntimeMode {
        None,
        ModeASequence,
        ModeBBodygroup,
        ModeCAddonCamera
    };

    enum class AdsModeCPhase {
        None,
        Calibrating,
        Entering,
        Active,
        Exiting
    };

    // Per-weapon scope mode: 0=disabled, 1=ADS only, 2=mixed
    enum ScopeMode {
        SCOPE_DISABLED = 0,
        SCOPE_ADS_ONLY = 1,
        SCOPE_MIXED = 2
    };

    void Init();
    void OnLevelInit();
    void OnLevelShutdown();

    // +zoom（由 BaseClient IN_KeyEvent 触发）。返回true表示Necola取得
    // raw key所有权，调用方必须同时消费本次press与后续matching release。
    bool OnZoomPressed(int keyNum);
    bool OnZoomReleased(int keyNum);

    // necola_ads keeps the existing click-toggle behavior when hold is disabled.
    void OnNecolaAdsPressed();
    // Engine-standard +/- command pair. Press delegates to the current weapon's
    // hold policy; release owns only a hold started by +necola_ads.
    void OnNecolaAdsPlusPressed();
    void OnNecolaAdsMinusReleased();
    // Direct ADS-level commands. Plain commands use the approved click-state
    // matrix; +/- pairs add matching Hold behavior for ADS1 through ADS4.
    void OnDirectAdsLevelPressed(AdsState target);
    void OnDirectAdsLevelPlusPressed(AdsState target);
    void OnDirectAdsLevelMinusReleased(AdsState target);
    // Raw input edges used by native middle-mouse integration.
    bool OnNecolaAdsHoldPressed(int keyNum);
    void OnNecolaAdsHoldReleased();
    void OnHoldAdsConfigurationChanged();
    void OnHoldAdsWeaponConfigurationChanged(int weaponId);

    // necola_ads_mixed command handler（MIXED状态切换）
    void OnMixedPressed();

    // necola_ads_foreceback command handler（从任意机瞄级别直接返回常态）
    void OnForcebackPressed();

    // necola_ads_back command handler（回到上一个ADS/MIXED状态）
    void OnAdsBackPressed();

    // 退出ADS（播放退出过渡动画）
    void ForceExitADS();
    // 静默退出ADS（不播放过渡动画，记录prev供necola_ads_back使用）
    void SilentExitADS();
    // 静默退出ADS但保留MIXED（mode B 专用：MIXED 态缺 ADS 动作时降级到 MIXED0，
    // 不清 bodygroup 缓存，MIXED 视觉值保持）
    void SilentExitAdsKeepMixed();
    // 静默退出MIXED（不播放过渡动画；savePrev=false时跳过prev记录，由SilentExitADS内部调用使用）
    void SilentExitMixed(bool savePrev = true);

    // 每帧更新：在FRAME_RENDER_START中直接写入m_nSequence和检查过渡状态。
    void FrameUpdate();

    // Called from the retail CalcViewModelView hook. Mode C calibrates one
    // identity-bound local pose, then applies it only to ViewModel inputs.
    void AdjustModeCViewModelCamera(C_BasePlayer* player,
        const Vector& originalEyeOrigin, const Vector& originalEyeAngles,
        Vector& adjustedEyeOrigin, Vector& adjustedEyeAngles);

    // Observe local/server-confirmed activities without replacing them.
    void ObserveModeCWeaponActivity(C_TerrorWeapon* weapon, int activity);

    // Attachment session teardown invalidates the identity behind Mode C.
    void OnScopeAddonRuntimeCleared();

    // 公开接口
    int GetAdsLevel() const { return m_adsState; }
    bool IsAdsActive() const {
        if (m_runtimeMode == AdsRuntimeMode::ModeCAddonCamera) {
            return m_modeCPhase == AdsModeCPhase::Calibrating
                || m_modeCPhase == AdsModeCPhase::Entering
                || m_modeCPhase == AdsModeCPhase::Active;
        }
        return m_adsState != ADS_NONE;
    }
    bool IsMixedActive() const { return m_isMixed; }
    bool NeedsRemapping() const {
        return ((m_runtimeMode == AdsRuntimeMode::ModeASequence
                || m_runtimeMode == AdsRuntimeMode::ModeBBodygroup)
            && m_adsState != ADS_NONE) || m_isMixed;
    }
    AdsRuntimeMode GetRuntimeMode() const { return m_runtimeMode; }
    // True when the current weapon model provides MIXED enter/exit transitions but
    // no MIXED-state idle/fire/reload activities (Mode B bodygroup asset).
    bool IsModeBAsset() const { return m_isModeBAsset; }
    // Session runtime mode for the current asset class: mode B assets run the
    // Mode A sequence pipeline with fallbacks but are tagged ModeBBodygroup.
    AdsRuntimeMode SessionRuntimeMode() const {
        return IsModeBAsset() ? AdsRuntimeMode::ModeBBodygroup
                              : AdsRuntimeMode::ModeASequence;
    }
    AdsModeCPhase GetModeCPhase() const { return m_modeCPhase; }
    bool IsModeCSession() const {
        return m_runtimeMode == AdsRuntimeMode::ModeCAddonCamera;
    }
    int GetCachedWeaponEntIdx() const { return m_cachedWeaponEntIdx; }
    bool GetCachedIsDualPistol() const { return m_cachedIsDualPistol; }

    // 将常态Activity映射为当前ADS级别/MIXED状态的对应Activity。
    // 无需映射时返回 -1。
    int GetAdsRemappedActivity(int normalActivity) const;

    // 将常态Activity映射为当前ADS级别的非MIXED版本Activity（忽略MIXED状态）。
    // 用于Mode 2 MIXED回退：当MIXED ACT无序列时，回退到非MIXED ADS ACT。
    int GetNonMixedAdsRemappedActivity(int normalActivity) const;

    // 检查当前武器是否有ADS idle动画（用于ScopeMode fallback）
    bool HasAdsAnimations() const { return m_hasAds1 || m_hasAds2 || m_hasAds3 || m_hasAds4; }

    // Transition state getters (used by IN_KeyEvent to block fire/reload during ADS transitions)
    bool IsAdsTransitioning() const { return m_isAdsTransitioning; }
    bool IsMixedTransitioning() const { return m_isMixedTransitioning; }

    // Check if ADS is enabled for the specified weapon (per-weapon ADS enable setting)
    bool IsWeaponAdsEnabled(int weaponId) const;
    bool IsHoldAdsEnabledForWeapon(int weaponId) const;
    bool ShouldUseHoldAdsForCurrentWeapon() const;
    bool IsHoldAdsKeyDown() const { return m_holdAdsKeyDown; }
    int GetHoldAdsKeyNum() const { return m_holdAdsKeyNum; }

    // 切换时保留ADS状态 (preserve ADS state when switching weapons)
    // True when the preserve feature is enabled for this weapon
    // (global mode 0=off, 1=on, 2=custom per-weapon).
    bool IsPreserveAdsEnabledForWeapon(int weaponId) const;

    // Save the current ADS state to the preserve slot of the cached (ADS-active)
    // weapon.  Called BEFORE SilentExitADS in weapon-change paths so a later
    // switch-back can restore the state.
    void SavePreservedAdsForCachedWeapon();

    // A deploy recv update can arrive before the active weapon, viewmodel weapon
    // handle and ModPoly model fields converge. Preserve that one-shot restore
    // intent so FrameUpdate can consume it after the existing model sync.
    void QueuePendingPreservedAdsRestore(C_BaseViewModel* viewModel,
        int serverSequence, const char* source, bool authoritativeSequence);

    // Restore the preserved ADS state when a deploy/draw server activity is received
    // for the current weapon.  Returns the ADS-remapped deploy sequence to apply,
    // or -1 when no restore should happen (feature disabled / no match / no ADS
    // animation available).  Caller applies the returned sequence.
    int TryRestorePreservedAdsOnDeploy(C_BaseViewModel* viewModel, int serverSequence, int serverAct);

    // Map a Necola custom activity enum value (>= 2001) to its name string.
    // Returns nullptr for unknown or engine-native activities.
    static const char* GetNecolaActivityName(int activity);

    // Look up a sequence for a Necola custom activity, using activity name string matching.
    // For engine-native activities (< 2001), falls back to SelectWeightedSequenceOffset.
    // Returns sequence index or -1.
    static int LookupSequenceForActivity(C_BaseAnimating* pAnim, int activity);

    // Same as LookupSequenceForActivity but randomly selects among multiple matching sequences.
    // Used at runtime for multi-sequence activities.
    static int LookupRandomSequenceForActivity(C_BaseAnimating* pAnim, int activity);

    // 获取原生瞄准镜武器的scope mode设置
    // 返回 -1 表示非原生瞄准镜武器
    int GetScopeMode(int weaponId) const;

    // 检查当前武器是否应屏蔽原生zoom（scope mode == ADS_ONLY）
    bool ShouldBlockNativeZoom(int weaponId) const;

    // 加载/保存ADS配置到FeatureConfig
    void LoadConfig(const nlohmann::json& doc);
    void SaveConfig(nlohmann::json& doc) const;

    // Check if crosshair should be hidden for the current ADS weapon based on per-weapon settings
    bool ShouldHideCrosshair() const;

    int GetAdsIdleSeq() const;
    int GetMixedIdleSeq() const;

    //use for Mod poly
    void ClearCache();

    // Invalidate model-dependent ADS/MIXED sequence caches after ModPoly changes
    // the local viewmodel model index.  Re-querying is deferred to ADS/MIXED input.
    void OnViewModelModelChanged(C_BaseViewModel* viewModel);

private:
    static constexpr int HOLD_ADS_COMMAND_KEY = -2;
    static constexpr int DIRECT_ADS_HOLD_KEY_BASE = -10;

    void ResetLevelTransientState(const char* reason);
    bool PerformDirectAdsLevel(AdsState target, bool holdOnlyFromNormal = false);

    AdsState m_adsState = ADS_NONE;
    AdsRuntimeMode m_runtimeMode = AdsRuntimeMode::None;
    // Asset classification cached by CacheMixedAnimations: an asset with MIXED
    // transitions but no MIXED-state acts is Mode B (bodygroup-driven visuals).
    bool m_isModeBAsset = false;
    AdsModeCPhase m_modeCPhase = AdsModeCPhase::None;
    bool m_isMixed = false;

    ViewModelScopeAddonPose m_modeCPoseIdentity{};
    CBaseHandle m_modeCWeaponHandle{};
    F::ViewModelCameraPose m_modeCLockedTargetPose{};
    bool m_modeCHasLockedTarget = false;
    // False before the first Mode C camera callback (controller values retain
    // diagnostic world-space meaning); true after the one-time local rebase.
    bool m_modeCControllerUsesViewSpace = false;
    struct ModeCPreserveBlock {
        CBaseHandle weaponHandle{};
        int weaponEntityIndex = -1;
        int weaponId = -1;
        const C_TerrorWeapon* weaponEntity = nullptr;
    };
    std::vector<ModeCPreserveBlock> m_modeCPreserveBlocks;

    // Transition flags: mutual exclusion between ADS and MIXED transitions
    bool m_isAdsTransitioning = false;
    bool m_isMixedTransitioning = false;
    float m_adsTransitionEndTime = 0.0f;
    float m_mixedTransitionEndTime = 0.0f;
    bool m_holdAdsKeyDown = false;
    bool m_holdAdsEngaged = false;
    int m_holdAdsKeyNum = -1;
    int m_holdAdsWeaponEntIndex = -1;
    int m_consumedZoomKeyNum = -1;

    int m_cachedWeaponEntIdx = -1;
    int m_cachedWeaponId = -1;
    bool m_cachedIsDualPistol = false;
    int m_cachedViewModelModelIndex = -1;
    bool m_adsAnimationCacheInvalidated = false;
    bool m_hasAds1 = false;
    bool m_hasAds2 = false;
    bool m_hasAds3 = false;
    bool m_hasAds4 = false;

    // 缓存过渡序列检测和IDLE activity映射
    struct AdsLevelCache {
        int idle = -1;
        int enterFromNormal = -1;
        int exitToNormal = -1;
        int idleToPrev = -1;        // ACT_XXX_VM_IDLE_TO_PREV (back to prev ADS from this level)
        int idleToMixedPrev = -1;   // ACT_XXX_VM_IDLE_TO_MIXED_PREV (back to prev MIXED from this level)
        int idleToMixedIdle = -1;   // ACT_XXX_VM_IDLE_TO_MIXED_IDLE (from normal back to MIXED at this level)
    };
    AdsLevelCache m_ads1;
    AdsLevelCache m_ads2;
    AdsLevelCache m_ads3;
    AdsLevelCache m_ads4;
    int m_ads1ToAds2 = -1;
    int m_ads2ToAds3 = -1;
    int m_ads3ToAds4 = -1;

    // MIXED state caches
    struct MixedCache {
        int idle = -1;
        int mixedOn = -1;
        int mixedOff = -1;
        int idleToNext = -1;          // MIXED_ACT_XXX_VM_IDLE_TO_NEXT (exit MIXED during level transition)
        int loweredToNext = -1;       // MIXED_ACT_XXX_VM_LOWERED_TO_NEXT (keep MIXED during level transition)
        int loweredToIdle = -1;       // MIXED_ACT_XXX_VM_LOWERED_TO_IDLE (exit MIXED, return to non-MIXED normal)
        int loweredToMixedIdle = -1;  // MIXED_ACT_XXX_VM_LOWERED_TO_MIXED_IDLE (keep MIXED, return to MIXED normal)
        int idleToMixedPrev = -1;     // MIXED_ACT_XXX_VM_IDLE_TO_MIXED_PREV (back to prev MIXED from this level)
        int idleToPrev = -1;          // MIXED_ACT_XXX_VM_IDLE_TO_PREV (back to prev non-MIXED ADS from this level)
        int enterFromMixedNormal = -1; // MIXED_ACT_XXX_VM_IDLE_TO_LOWERED (from MIXED0 directly to this level)
    };
    bool m_hasMixedNormal = false;
    bool m_hasMixedAds1 = false;
    bool m_hasMixedAds2 = false;
    bool m_hasMixedAds3 = false;
    bool m_hasMixedAds4 = false;
    MixedCache m_mixedNormal;
    MixedCache m_mixedAds1;
    MixedCache m_mixedAds2;
    MixedCache m_mixedAds3;
    MixedCache m_mixedAds4;

    bool IsNativeScopeWeapon(int weaponId) const;
    bool IsDualPistolCheck(C_TerrorWeapon* weapon) const;
    // Returns the NECOLA weapon ID, substituting NECOLA_WEAPON_PISTOL_DUAL for dual-wielded pistols
    int GetNormalizedWeaponId(C_TerrorWeapon* weapon) const;
    void CacheAdsAnimations(C_BaseViewModel* viewModel);
    void CacheMixedAnimations(C_BaseViewModel* viewModel);
    void SetStateWithTransition(C_BaseViewModel* viewModel, C_TerrorWeapon* weapon, AdsState from, AdsState to);
    bool TryBeginModeC(C_BaseViewModel* viewModel, C_TerrorWeapon* weapon,
        const ViewModelScopeAddonPose& pose);
    void BeginModeCExit();
    void ResetModeCImmediate(const char* reason = nullptr);
    void FinishModeCExit();
    bool ModeCPoseIdentityMatches(const ViewModelScopeAddonPose& pose) const;
    bool ValidateModeCSession(C_BasePlayer* local, C_BaseViewModel*& viewModel,
        C_TerrorWeapon*& weapon);
    bool ModeCWeaponIdentityMatches(C_TerrorWeapon* weapon) const;
    bool IsModeCReloadOrShoveActivity(C_TerrorWeapon* weapon,
        int activity) const;
    bool ModeCPreserveBlockMatches(const ModeCPreserveBlock& block,
        C_TerrorWeapon* weapon, int weaponId) const;
    bool IsModeCPreserveBlocked(C_TerrorWeapon* weapon, int weaponId) const;
    void AddModeCPreserveBlock(C_TerrorWeapon* weapon, int weaponId);
    void RemoveModeCPreserveBlock(C_TerrorWeapon* weapon, int weaponId);

    // 核心ADS状态切换逻辑（OnZoomPressed和OnNecolaAdsPressed共用）
    void PerformAdsToggle();
    bool PerformHoldAdsEnter();
    // 核心MIXED状态切换逻辑
    void PerformMixedToggle();
    // 核心ADS回退逻辑（OnAdsBackPressed使用）
    void PerformAdsBack(C_BaseViewModel* viewModel, C_TerrorWeapon* weapon);
    // 选择当前状态→prev状态的回退ACT，无匹配时返回-1（纯逻辑，不依赖viewModel）
    int SelectAdsBackTransAct() const;
    // 选择当前状态→prev状态的回退缓存序列索引，无匹配或模型不含对应序列时返回-1（直接读缓存，不再查找）
    int SelectAdsBackTransSeq() const;

    // Previous state tracking for necola_ads_back
    bool m_hasPrevState = false;
    AdsState m_prevAdsState = ADS_NONE;
    bool m_prevIsMixed = false;

    // Preserve-on-switch slot: stores the last ADS state a weapon was left in,
    // keyed by weapon type + entIndex.  One slot for the primary slot and one for
    // the secondary slot (pistol/melee).
    struct PreserveSlot {
        AdsState adsState = ADS_NONE;
        bool isMixed = false;
        int weaponType = -1;
        int weaponEntIdx = -1;
    };
    PreserveSlot m_preservePrimary;
    PreserveSlot m_preserveSecondary;

    static constexpr float PENDING_PRESERVE_RESTORE_TIMEOUT = 1.0f;
    struct PendingPreserveRestore {
        bool active = false;
        CBaseHandle weaponHandle{};
        CBaseHandle viewModelHandle{};
        int weaponEntityIndex = -1;
        int weaponId = -1;
        int viewModelEntityIndex = -1;
        int serverSequence = -1;
        bool authoritativeSequence = false;
        float expiresAt = 0.0f;
    };
    PendingPreserveRestore m_pendingPreserveRestore;

    bool IsPrimarySlotWeapon(int weaponId) const;
    PreserveSlot& GetPreserveSlotForWeaponId(int weaponId);
    const PreserveSlot& GetPreserveSlotForWeaponId(int weaponId) const;
    // Save {m_adsState, m_isMixed, current weapon} to the current weapon's slot.
    void UpdatePreserveSlotForCurrentWeapon();
    bool ProcessPendingPreservedAdsRestore(C_BaseViewModel* viewModel,
        C_TerrorWeapon* weapon);
    void ClearPendingPreservedAdsRestore(const char* reason = nullptr);

    // Restore m_nLayerSequence to the server's normal (non-ADS) sequence and
    // invalidate SequenceModify caches.  Called when exiting ADS to prevent
    // residual ADS sequences from replaying on subsequent actions.
    void RestoreNormalLayerSequence(C_BaseViewModel* viewModel);

    // Check if current state has MIXED animations
    bool HasMixedForCurrentState() const;

};

inline AdsSupport AdsMgr;

} // namespace F
