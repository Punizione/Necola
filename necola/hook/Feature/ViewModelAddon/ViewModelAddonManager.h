#pragma once

#include "ViewModelAddonConfig.h"
#include "ViewModelAddonModelValidator.h"
#include "../ViewModelCamera/ViewModelCameraTransform.h"

#include <cstddef>
#include <string>
#include <unordered_map>
#include <vector>

struct DrawModelState_t;
struct ModelRenderInfo_t;

struct CurrentViewModelAddonContext {
	C_TerrorWeapon* weapon = nullptr;
	C_BaseViewModel* viewModel = nullptr;
	const model_t* model = nullptr;
	int weaponId = -1;
	int skin = 0;
	int body = 0;
	std::string visibleModel;
	std::string sourceModel;
	std::string viewModelAssetId;
};

struct ViewModelScopeAddonPose {
	int weaponEntityIndex = -1;
	int viewModelEntityIndex = -1;
	const C_TerrorWeapon* weaponEntity = nullptr;
	const C_BaseViewModel* viewModelEntity = nullptr;
	const model_t* viewModelModel = nullptr;
	const C_ViewmodelAttachmentModel* attachmentEntity = nullptr;
	const void* profileIdentity = nullptr;
	// Complete ncl_addon_ads camera frame relative to ncl_addon_root.
	// Type 4 compiled bone axes: +Y Forward, -X Left, +Z Up.
	F::ViewModelCameraPose rootToCameraLocatorPose{};
	float cameraBackwardDistance = 0.0f;
};

inline bool ViewModelAddonSupportsWeapon(int weaponId) {
	switch(weaponId) {
		case WEAPON_PISTOL:
		case WEAPON_UZI:
		case WEAPON_PUMP_SHOTGUN:
		case WEAPON_AUTO_SHOTGUN:
		case WEAPON_M16A1:
		case WEAPON_HUNTING_RIFLE:
		case WEAPON_MAC10:
		case WEAPON_CHROME_SHOTGUN:
		case WEAPON_SCAR:
		case WEAPON_MILITARY_SNIPER:
		case WEAPON_SPAS:
		case WEAPON_GRENADE_LAUNCHER:
		case WEAPON_AK47:
		case WEAPON_DEAGLE:
		case WEAPON_MP5:
		case WEAPON_SSG552:
		case WEAPON_AWP:
		case WEAPON_SCOUT:
		case WEAPON_M60:
		case WEAPON_MELEE:
			return true;
		default:
			return false;
	}
}

inline bool ViewModelAddonTypeAllowedForWeapon(int weaponId,
		ViewModelAddonType type) {
	return IsSupportedViewModelAddonType(type)
		&& ViewModelAddonSupportsWeapon(weaponId)
		&& !(weaponId == WEAPON_MELEE && ViewModelAddonIsScope(type));
}

class ViewModelAddonManager {
public:
	void Initialize();
	void Shutdown();
	void OnLevelInit();
	void OnLevelShutdown();
	void ReloadFromCurrentCatalog();

	void DrawForViewModel(const DrawModelState_t& state,
		const ModelRenderInfo_t& info, matrix3x4_t* parentBoneToWorld);

	bool SetRuntimeEnabled(bool enabled);
	bool ResolveCurrentContext(CurrentViewModelAddonContext& context,
		std::string& error);
	bool AttachToCurrentLeftThumbTip(const std::string& addonId, std::string& result);
	bool TryGetCurrentScopeAddonPose(C_BaseViewModel* viewModel,
		C_TerrorWeapon* weapon, ViewModelScopeAddonPose& pose) const;
	bool BeginModeCCalibration(const ViewModelScopeAddonPose& pose);
	bool CaptureModeCCameraSample(C_BasePlayer* player,
		const Vector& rawOrigin, const Vector& rawAngles,
		const Vector& appliedDiagnosticWorldOffset);
	bool CaptureModeCVerificationCamera(C_BasePlayer* player,
		const Vector& rawOrigin, const Vector& rawAngles);
	bool TryConsumeModeCCalibrationTarget(C_BaseViewModel* viewModel,
		C_TerrorWeapon* weapon, F::ViewModelCameraPose& target);
	void ArmModeCVerification();
	void CancelModeCCalibration();
	void SetScopeAddonAdsActive(bool active);
	void SetScopeAddonModeCSessionActive(bool active);
	void ClearScopeAddonRuntimeState();
	bool RuntimeEnabled() const;
	bool IsDrawingAddon() const { return m_drawingAddon; }
	const std::string& Status() const { return m_status; }

private:
	struct ResolvedSlot {
		ViewModelAddonSlotConfig config;
		std::string mdl;
		ViewModelAddonType type = ViewModelAddonType::Static;
		const model_t* model = nullptr;
		C_ViewmodelAttachmentModel* entity = nullptr;
		int lastAdvancedFrame = -1;
		bool creationAttempted = false;
		bool rootTransformFailureReported = false;
		bool drawSubmissionReported = false;
		int parentBone = -1;
		int idleSequence = -1;
		int idleAdsSequence = -1;
		int addonRootBone = -1;
		int adsBone = -1;
		int selectedSequence = -1;
		bool scopeMetadataResolved = false;
		bool scopeMetadataFailureReported = false;
		F::ViewModelCameraPose rootToCameraLocatorPose{};
		bool cameraLocatorAttempted = false;
		bool cameraLocatorResolved = false;
		bool cameraLocatorFailureReported = false;
	};

	struct ResolvedProfile {
		int weaponId = -1;
		std::string assetId;
		std::string sourceModel;
		std::vector<ResolvedSlot> slots;
	};

	void BuildValidatedProfiles(bool refreshCatalog);
	void ResetTransientState();
	void ReleaseAttachmentEntities();
	void ReleaseActiveViewModelSession();
	void InvalidateScopeAddonPose();
	const std::string* ResolveCurrentAssetId(const std::string& modelPath);
	ResolvedProfile* ResolveProfile(int weaponId, const std::string& assetId);

	std::unordered_map<std::string, ResolvedProfile> m_profiles;
	std::unordered_map<std::string, std::string> m_originalAssetIds;
	std::unordered_map<std::string, std::string> m_sessionAssetCache;
	const model_t* m_cachedLookupModel = nullptr;
	int m_cachedLookupWeaponId = -1;
	ResolvedProfile* m_cachedActiveProfile = nullptr;
	const model_t* m_cachedParentModel = nullptr;
	ResolvedProfile* m_cachedParentProfile = nullptr;
	struct ScopeAddonRuntimeState {
		ViewModelScopeAddonPose pose;
		bool valid = false;
	};
	ScopeAddonRuntimeState m_scopeRuntime;
	struct ModeCCalibrationState {
		ViewModelScopeAddonPose poseIdentity;
		F::ViewModelCameraPose rawCameraWorld{};
		F::ViewModelCameraPose pendingTarget{};
		Vector appliedDiagnosticWorldOffset{};
		int cameraFrame = -1;
		bool requested = false;
		bool cameraSampleReady = false;
		bool targetReady = false;
	};
	ModeCCalibrationState m_modeCCalibration;
	F::ViewModelCameraPose m_modeCVerificationCameraWorld{};
	int m_modeCVerificationFrame = -1;
	bool m_modeCVerificationPending = false;
	bool m_modeCVerificationSampleReady = false;
	bool m_modeCVerificationReported = false;
	bool m_scopeAddonAdsActive = false;
	bool m_scopeModeCSessionActive = false;
	bool m_drawingAddon = false;
	bool m_initialized = false;
	std::string m_status = "未初始化";
};

namespace F { inline ViewModelAddonManager ViewModelAddonMgr; }
