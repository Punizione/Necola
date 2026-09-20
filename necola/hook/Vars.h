#pragma once

#include <cstdlib>
#include <inipp.h>
#include <filesystem>
#include <fstream>

class CGlobal_Vars
{
public:
    std::string menuVersion = "1.4.1_260920";

    //necola 1.0 feature
    bool openStatuStatistics = false;
    bool openKillStatistics = false;
    bool useConfigWithStats = false;
    // Kill-count tracking mode: 1=per chapter, 2=per game session, 3=persistent
    // (see KS_MODE_* constants in KillStatistics.h; synced from FeatureConfig.json at startup)
    int killCountMode = 2;

    //necola 1.1alpha feature
    bool enableModelPolymorphism = false;
    int maxValueForPolymorphism = 3;
    //necola 1.1beta feature
    int modelPolymorphismMode = 1;
    bool modelPolymorphismNoWorldModelReplace = false;
    bool modelPolymorphismNoDefaultVModel = false;

	//necola 1.2beta feature
    bool openInspect = true;
    int inspectKey = 0x52;
    int helpingHandRandom = 0;
    bool inspectIgnoreAmmo = false;

    //necola 1.3 feature
    bool shootingParticlesFXChange = false;
    bool customParticleManifest = false;
    // Scene particle play mode: 0=默认(TerrorPlayer), 1=跳舞(ViewModel)
    int sceneParticlePlayMode = 0;
    // Tracer self-only mode: when true, custom tracers only apply to the local player
    bool tracerOnlySelf = false;
    
    bool animSequenceModify = false;
    bool ignoreShotgunSequence = false;
    bool sequenceLog = false;

    // ViewModel addon diagnostics from catalog, config, menu and runtime paths.
    bool viewModelAddonEnabled = false;
    bool viewModelAddonLog = false;

    // SequenceModify per-weapon mode: 0=全局关, 1=全局开, 2=自定义
    int sequenceModifyMode = 1;
    // Per-weapon SequenceModify toggles (effective only when sequenceModifyMode == 2)
    bool seqModifyEnablePistol = true;
    bool seqModifyEnablePistolDual = true;
    bool seqModifyEnableDeagle = true;

    bool seqModifyEnableUzi = true;
    bool seqModifyEnableMac10 = true;
    bool seqModifyEnableMP5 = true;
    bool seqModifyEnablePumpShotgun = true;
    bool seqModifyEnableAutoShotgun = true;
    bool seqModifyEnableChromeShotgun = true;
    bool seqModifyEnableSpas = true;
    bool seqModifyEnableM16A1 = true;
    bool seqModifyEnableScar = true;
    bool seqModifyEnableAK47 = true;
    bool seqModifyEnableSSG552 = true;
    bool seqModifyEnableM60 = true;
    bool seqModifyEnableHuntingRifle = true;
    bool seqModifyEnableMilitarySniper = true;
    bool seqModifyEnableAWP = true;
    bool seqModifyEnableScout = true;
    bool seqModifyEnableGrenadeLauncher = true;
    bool seqModifyEnableMeleeBat = true;
    bool seqModifyEnableMeleeCricketbat = true;
    bool seqModifyEnableMeleeCrowbar = true;
    bool seqModifyEnableMeleeGuitar = true;
    bool seqModifyEnableMeleeFireaxe = true;
    bool seqModifyEnableMeleePan = true;
    bool seqModifyEnableMeleeGolfclub = true;
    bool seqModifyEnableMeleeKatana = true;
    bool seqModifyEnableMeleeKnife = true;
    bool seqModifyEnableMeleeMachete = true;
    bool seqModifyEnableMeleePitchfork = true;
    bool seqModifyEnableMeleeShield = true;
    bool seqModifyEnableMeleeShovel = true;
    bool seqModifyEnableMeleeTonfa = true;
    bool seqModifyEnableFirstaidKit = true;
    bool seqModifyEnableDefibrillator = true;
    bool seqModifyEnableUpgradepackIncendiary = true;
    bool seqModifyEnableUpgradepackExplosive = true;
    bool seqModifyEnableMolotov = true;
    bool seqModifyEnablePipebomb = true;
    bool seqModifyEnableVomitjar = true;
    bool seqModifyEnablePainpills = true;
    bool seqModifyEnableAdrenaline = true;


    bool enableEntityDisslvor = false;

    // AdsSupport feature (纯客户端动画)
    bool enableAdsSupport = false;
    bool adsLog = false;
    // Mode C attachment-camera diagnostics, independent from general ADS logs.
    bool adsModeCLog = false;
    // Scope render-target and FullFrameFB compatibility diagnostics.
    bool adsScopeLog = false;
    // ADS切换时禁用开火与换弹（过渡动画期间屏蔽+attack/+attack2/+reload）
    bool adsDisableFireDuringTransition = true;
    // Prefer empty-magazine reload activities before ordinary reload.
    bool adsEmptyReload = false;
    // 禁用鼠标中键（+zoom）触发ADS切换
    bool adsDisableMiddleMouseToggle = false;
    // 禁用e触发MIXED
    bool adsDisableUseToggle = false;
    // Hold ADS mode: 0=global off, 1=global on, 2=per-weapon custom.
    // Per-weapon switches are deliberately default-off and are read only in mode 2.
    int adsHoldMode = 0;
    bool adsHoldPistol = false;
    bool adsHoldPistolDual = false;
    bool adsHoldDeagle = false;
    bool adsHoldUzi = false;
    bool adsHoldMac10 = false;
    bool adsHoldMP5 = false;
    bool adsHoldPumpShotgun = false;
    bool adsHoldChromeShotgun = false;
    bool adsHoldAutoShotgun = false;
    bool adsHoldSpas = false;
    bool adsHoldM16A1 = false;
    bool adsHoldScar = false;
    bool adsHoldAK47 = false;
    bool adsHoldSSG552 = false;
    bool adsHoldHuntingRifle = false;
    bool adsHoldMilitarySniper = false;
    bool adsHoldScout = false;
    bool adsHoldAWP = false;
    bool adsHoldM60 = false;
    bool adsHoldGrenadeLauncher = false;
    // Independent lens RT. The second scene pass is still strictly on-demand.
    bool adsScopeRenderTarget = true;
    bool adsScopeCompatibility = true;
    // NecolaScope RT size is a semi-hidden FeatureConfig.json knob:
    // AdsSupport.ScopeRenderTargetSize (integer; 256/512/1024 accepted, missing
    // or invalid → 512). Read once at entry before the native RT allocation
    // window; never written back by SaveConfig.
    int adsScopeRenderTargetSize = 512;
    float adsScopeZoomMin = 1.0f;
    float adsScopeZoomMax = 32.0f;
    float adsScopeZoomStep = 0.5f;
    float adsScopeZoomDefault = 2.0f;
    bool adsScopeSaveZoom = false;
    bool adsScopeWheelZoom = true;
    int adsScopeRenderEveryNFrames = 1;
    // Per-weapon ADS crosshair hide: 0=全局关, 1=全局开, 2=自定义(per-weapon)
    int adsHideCrosshairMode = 0;
    // Per-weapon ADS crosshair hide toggles (only effective when mode == 2)
    bool adsHideCrosshairPistol = false;
    bool adsHideCrosshairUzi = false;
    bool adsHideCrosshairPumpShotgun = false;
    bool adsHideCrosshairAutoShotgun = false;
    bool adsHideCrosshairM16A1 = false;
    bool adsHideCrosshairHuntingRifle = false;
    bool adsHideCrosshairMac10 = false;
    bool adsHideCrosshairChromeShotgun = false;
    bool adsHideCrosshairScar = false;
    bool adsHideCrosshairMilitarySniper = false;
    bool adsHideCrosshairSpas = false;
    bool adsHideCrosshairGrenadeLauncher = false;
    bool adsHideCrosshairAK47 = false;
    bool adsHideCrosshairDeagle = false;
    bool adsHideCrosshairMP5 = false;
    bool adsHideCrosshairSSG552 = false;
    bool adsHideCrosshairAWP = false;
    bool adsHideCrosshairScout = false;
    bool adsHideCrosshairM60 = false;
    bool adsHideCrosshairPistolDual = false;
    // Per-weapon scope settings: 0=关闭, 1=仅机瞄, 2=混合
    int adsScopeMilitarySniper = 0;
    int adsScopeHuntingRifle = 0;
    int adsScopeSSG552 = 0;
    int adsScopeAWP = 0;
    int adsScopeScout = 0;

    // Per-weapon ADS enable toggles (武器独立ADS开关)
    bool adsEnablePistol = true;
    bool adsEnablePistolDual = true;
    bool adsEnableDeagle = true;
    bool adsEnableUzi = true;
    bool adsEnableMac10 = true;
    bool adsEnableMP5 = true;
    bool adsEnablePumpShotgun = true;
    bool adsEnableChromeShotgun = true;
    bool adsEnableAutoShotgun = true;
    bool adsEnableSpas = true;
    bool adsEnableM16A1 = true;
    bool adsEnableScar = true;
    bool adsEnableAK47 = true;
    bool adsEnableSSG552 = true;
    bool adsEnableHuntingRifle = true;
    bool adsEnableMilitarySniper = true;
    bool adsEnableScout = true;
    bool adsEnableAWP = true;
    bool adsEnableM60 = true;
    bool adsEnableGrenadeLauncher = true;
    bool adsEnableMelee = true;

    // 切换时保留ADS状态 (switch weapon keeps its last ADS state)
    // 0=global off, 1=global on, 2=custom per-weapon
    int adsPreserveSwitchMode = 0;
    // Per-weapon preserve toggles (only effective when mode == 2)
    bool adsPreserveSwitchPistol = true;
    bool adsPreserveSwitchPistolDual = true;
    bool adsPreserveSwitchDeagle = true;
    bool adsPreserveSwitchUzi = true;
    bool adsPreserveSwitchMac10 = true;
    bool adsPreserveSwitchMP5 = true;
    bool adsPreserveSwitchPumpShotgun = true;
    bool adsPreserveSwitchChromeShotgun = true;
    bool adsPreserveSwitchAutoShotgun = true;
    bool adsPreserveSwitchSpas = true;
    bool adsPreserveSwitchM16A1 = true;
    bool adsPreserveSwitchScar = true;
    bool adsPreserveSwitchAK47 = true;
    bool adsPreserveSwitchSSG552 = true;
    bool adsPreserveSwitchHuntingRifle = true;
    bool adsPreserveSwitchMilitarySniper = true;
    bool adsPreserveSwitchScout = true;
    bool adsPreserveSwitchAWP = true;
    bool adsPreserveSwitchM60 = true;
    bool adsPreserveSwitchGrenadeLauncher = true;
    bool adsPreserveSwitchMeleeBat = true;
    bool adsPreserveSwitchMeleeCricketbat = true;
    bool adsPreserveSwitchMeleeCrowbar = true;
    bool adsPreserveSwitchMeleeGuitar = true;
    bool adsPreserveSwitchMeleeFireaxe = true;
    bool adsPreserveSwitchMeleePan = true;
    bool adsPreserveSwitchMeleeGolfclub = true;
    bool adsPreserveSwitchMeleeKatana = true;
    bool adsPreserveSwitchMeleeKnife = true;
    bool adsPreserveSwitchMeleeMachete = true;
    bool adsPreserveSwitchMeleePitchfork = true;
    bool adsPreserveSwitchMeleeShield = true;
    bool adsPreserveSwitchMeleeShovel = true;
    bool adsPreserveSwitchMeleeTonfa = true;
    // Legacy aggregate setting used as the fallback when loading old configs.
    bool adsPreserveSwitchMelee = true;

    bool enableHeapSizeHook = false;

    int injectWaitTime = 0;

	void Load();
};

namespace G { inline CGlobal_Vars Vars; }
