#include "ViewModelAddonManager.h"
#include "../AdsSupport/AdsSupport.h"

#include "ViewModelAddonCatalog.h"
#include "ViewModelAddonModelAccess.h"
#include "ViewModelAttachmentBridge.h"
#include "../../Vars.h"
#include "../ModPolymorphism/ModPolymorphism.h"
#include "../ModPolymorphism/AddonVPKLoader.h"
#include "../../../sdk/utils/FeatureConfigManager.h"
#include "../../../sdk/utils/ModelIdentity.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <vector>

#include <spdlog/spdlog.h>

namespace {

constexpr int MAX_PARENT_BONES = ViewModelAddonConfig::MAX_PARENT_BONES;
constexpr std::size_t MAX_IDENTITY_MDL_BYTES = 32u * 1024u * 1024u;
constexpr const char* LEFT_THUMB_TIP_BONE_NAME = "ValveBiped.Bip01_L_Finger02";
constexpr float THUMB_PREVIEW_OFFSET_Z = 1.0f;

float ResolveRuntimeEntityScale(ViewModelAddonType type, const model_t* model,
		float requestedScale) {
	if(!ViewModelAddonSupportsScale(type)) return 1.0f;
	if(!model || !I::ModelInfo) return requestedScale;
	const studiohdr_t* header = I::ModelInfo->GetStudiomodel(model);
	if(header && header->numbones == 1
			&& (header->flags & STUDIOHDR_FLAGS_STATIC_PROP) == 0) {
		// Retail C_BaseAnimating scales the root bone and then scales the sole
		// bone-to-world matrix again for one-bone animated models. Compensate at
		// the engine input so the saved/editor scale remains the effective scale.
		return std::sqrt(requestedScale);
	}
	return requestedScale;
}

std::string ToLowerModelPath(std::string value) {
	std::replace(value.begin(), value.end(), '\\', '/');
	std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
		return static_cast<char>(std::tolower(c));
	});
	return value;
}

bool EqualsAsciiCaseInsensitive(const char* lhs, const char* rhs) {
	if(!lhs || !rhs) return false;
	while(*lhs && *rhs) {
		const auto left = static_cast<unsigned char>(*lhs++);
		const auto right = static_cast<unsigned char>(*rhs++);
		if(std::tolower(left) != std::tolower(right)) return false;
	}
	return *lhs == '\0' && *rhs == '\0';
}

bool IsFiniteVector(const Vector& value) {
	return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

bool IsValidCameraBackwardDistance(float value) {
	return std::isfinite(value)
		&& value >= ViewModelAddonConfig::MIN_CAMERA_BACKWARD_DISTANCE
		&& value <= ViewModelAddonConfig::MAX_CAMERA_BACKWARD_DISTANCE;
}

std::string ProfileKey(int weaponId, const std::string& assetId) {
	return std::to_string(weaponId) + "\n" + assetId;
}

bool HashGameModel(const std::string& path, std::string& assetId) {
	if(!I::FileSystem) return false;
	FileHandle_t file = I::FileSystem->Open(path.c_str(), "rb", "GAME");
	if(!file || file == FILESYSTEM_INVALID_HANDLE) return false;
	const unsigned int size = I::FileSystem->Size(file);
	if(size == 0 || size > MAX_IDENTITY_MDL_BYTES) {
		I::FileSystem->Close(file);
		return false;
	}
	std::vector<std::uint8_t> bytes(size);
	const int read = I::FileSystem->Read(bytes.data(), static_cast<int>(size), file);
	const bool readable = read == static_cast<int>(size) && I::FileSystem->IsOk(file);
	I::FileSystem->Close(file);
	if(!readable) return false;
	ModelIdentity::Sha256Hasher hasher;
	std::string digest;
	return hasher.IsValid() && hasher.Update(bytes.data(), bytes.size())
		&& hasher.Finish(digest)
		&& ModelIdentity::BuildViewModelAssetId(path, digest, assetId);
}

void ConcatTransforms(const matrix3x4_t& first, const matrix3x4_t& second,
		matrix3x4_t& output) {
	for(int row = 0; row < 3; ++row) {
		for(int column = 0; column < 3; ++column) {
			output[row][column] = first[row][0] * second[0][column]
				+ first[row][1] * second[1][column]
				+ first[row][2] * second[2][column];
		}
		output[row][3] = first[row][0] * second[0][3]
			+ first[row][1] * second[1][3]
			+ first[row][2] * second[2][3] + first[row][3];
	}
}

void AngleMatrix(const Vector& angles, const Vector& position, matrix3x4_t& matrix) {
	const float pitch = DEG2RADF(angles.x);
	const float yaw = DEG2RADF(angles.y);
	const float roll = DEG2RADF(angles.z);
	const float sp = std::sin(pitch), cp = std::cos(pitch);
	const float sy = std::sin(yaw), cy = std::cos(yaw);
	const float sr = std::sin(roll), cr = std::cos(roll);
	matrix[0][0] = cp * cy;
	matrix[1][0] = cp * sy;
	matrix[2][0] = -sp;
	matrix[0][1] = sr * sp * cy + cr * -sy;
	matrix[1][1] = sr * sp * sy + cr * cy;
	matrix[2][1] = sr * cp;
	matrix[0][2] = cr * sp * cy + -sr * -sy;
	matrix[1][2] = cr * sp * sy + -sr * cy;
	matrix[2][2] = cr * cp;
	matrix[0][3] = position.x;
	matrix[1][3] = position.y;
	matrix[2][3] = position.z;
}

bool NormalizeBoneMatrix(const matrix3x4_t& input, matrix3x4_t& normalized,
		std::string& error) {
	constexpr float axisLengthEpsilon = 1.0e-6f;
	constexpr float orthonormalTolerance = 1.0e-3f;
	Vector axes[3];
	for(int row = 0; row < 3; ++row) {
		if(!std::isfinite(input[row][3])) {
			error = "bone transform contains a non-finite origin";
			return false;
		}
		normalized[row][3] = input[row][3];
	}
	for(int column = 0; column < 3; ++column) {
		const Vector source{input[0][column], input[1][column], input[2][column]};
		if(!IsFiniteVector(source)) {
			error = "bone transform contains a non-finite basis";
			return false;
		}
		const float lengthSquared = source.Dot(source);
		if(!std::isfinite(lengthSquared)
				|| lengthSquared <= axisLengthEpsilon * axisLengthEpsilon) {
			error = "bone transform contains a degenerate basis";
			return false;
		}
		axes[column] = source / std::sqrt(lengthSquared);
		for(int row = 0; row < 3; ++row)
			normalized[row][column] = axes[column][row];
	}
	if(std::fabs(axes[0].Dot(axes[1])) > orthonormalTolerance
			|| std::fabs(axes[0].Dot(axes[2])) > orthonormalTolerance
			|| std::fabs(axes[1].Dot(axes[2])) > orthonormalTolerance) {
		error = "bone transform basis is not orthogonal";
		return false;
	}
	const float handedness = axes[0].Cross(axes[1]).Dot(axes[2]);
	if(!std::isfinite(handedness)
			|| handedness <= 1.0f - orthonormalTolerance) {
		error = "bone transform basis is mirrored or degenerate";
		return false;
	}
	return true;
}

bool ConvertCompiledBonePoseToCamera(const F::ViewModelCameraPose& bonePose,
		F::ViewModelCameraPose& cameraPose, std::string& error) {
	cameraPose = F::ViewModelCameraTransform::IdentityPose();
	matrix3x4_t boneMatrix{};
	matrix3x4_t cameraMatrix{};
	if(!F::ViewModelCameraTransform::MatrixFromPose(bonePose, boneMatrix)) {
		error = "could not materialize the camera bone transform";
		return false;
	}
	for(int row = 0; row < 3; ++row) {
		// The type 4 camera contract uses compiled bone +Y as camera Forward,
		// -X as camera Left, and +Z as camera Up. This proper +90-degree
		// Z-axis basis change preserves the authored ncl_addon_ads origin.
		cameraMatrix[row][0] = boneMatrix[row][1];
		cameraMatrix[row][1] = -boneMatrix[row][0];
		cameraMatrix[row][2] = boneMatrix[row][2];
		cameraMatrix[row][3] = boneMatrix[row][3];
	}
	if(!F::ViewModelCameraTransform::PoseFromRigidMatrix(
			cameraMatrix, cameraPose)) {
		error = "the ViewModel-to-camera bone basis conversion is invalid";
		return false;
	}
	return true;
}

bool ResolveWorldCameraTransformFromAdsBone(const matrix3x4_t& adsBoneToWorld,
		F::ViewModelCameraPose& cameraWorld, std::string& error) {
	matrix3x4_t normalizedAds{};
	F::ViewModelCameraPose adsWorld{};
	if(!NormalizeBoneMatrix(adsBoneToWorld, normalizedAds, error)) return false;
	if(!F::ViewModelCameraTransform::PoseFromRigidMatrix(normalizedAds, adsWorld)) {
		error = "the ncl_addon_ads world transform is not rigid";
		return false;
	}
	return ConvertCompiledBonePoseToCamera(adsWorld, cameraWorld, error);
}

bool ResolveCameraTransformInBoneRootSpace(
		const matrix3x4_t& rootBoneToWorld,
		const matrix3x4_t& adsBoneToWorld,
		F::ViewModelCameraPose& rootToCameraLocator,
		std::string& error) {
	rootToCameraLocator = F::ViewModelCameraTransform::IdentityPose();
	matrix3x4_t normalizedRoot{};
	matrix3x4_t normalizedAds{};
	if(!NormalizeBoneMatrix(rootBoneToWorld, normalizedRoot, error)
			|| !NormalizeBoneMatrix(adsBoneToWorld, normalizedAds, error))
		return false;

	F::ViewModelCameraPose rootWorld{};
	F::ViewModelCameraPose adsWorld{};
	F::ViewModelCameraPose worldToRoot{};
	F::ViewModelCameraPose rootToAds{};
	if(!F::ViewModelCameraTransform::PoseFromRigidMatrix(normalizedRoot, rootWorld)
			|| !F::ViewModelCameraTransform::PoseFromRigidMatrix(normalizedAds, adsWorld)
			|| !F::ViewModelCameraTransform::Invert(rootWorld, worldToRoot)
			|| !F::ViewModelCameraTransform::Compose(
				worldToRoot, adsWorld, rootToAds)) {
		error = "could not resolve the root-relative camera bone transform";
		return false;
	}

	return ConvertCompiledBonePoseToCamera(
		rootToAds, rootToCameraLocator, error);
}

void MatrixAngles(const matrix3x4_t& matrix, Vector& angles) {
	const float horizontal = std::sqrt(matrix[0][0] * matrix[0][0]
		+ matrix[1][0] * matrix[1][0]);
	angles.x = RAD2DEGF(std::atan2(-matrix[2][0], horizontal));
	angles.y = RAD2DEGF(std::atan2(matrix[1][0], matrix[0][0]));
	angles.z = RAD2DEGF(std::atan2(matrix[2][1], matrix[2][2]));
}

void BuildRuntimeAttachmentRoot(const matrix3x4_t& parentBoneToWorld,
		const Vector& localAngles, const Vector& localPosition,
		matrix3x4_t& output) {
	matrix3x4_t local{};
	AngleMatrix(localAngles, localPosition, local);
	// Runtime attachments are true children of the selected ViewModel bone:
	// their saved local transform follows both the animated parent position and
	// orientation. The editor uses the same composition while keeping the
	// editable and persisted values in this bone-local coordinate system.
	ConcatTransforms(parentBoneToWorld, local, output);
}

} // namespace

void ViewModelAddonManager::Initialize() {
	F::ViewModelAttachmentEntityBridge.Initialize();
	m_initialized = true;
	if(RuntimeEnabled()) BuildValidatedProfiles(true);
	else m_status = "运行时已关闭";
}

void ViewModelAddonManager::Shutdown() {
	ResetTransientState();
	m_profiles.clear();
	m_originalAssetIds.clear();
	F::ViewModelAttachmentEntityBridge.Shutdown();
	m_initialized = false;
	m_status = "已关闭";
}

void ViewModelAddonManager::OnLevelInit() { ResetTransientState(); }
void ViewModelAddonManager::OnLevelShutdown() { ResetTransientState(); }

void ViewModelAddonManager::ResetTransientState() {
	ReleaseActiveViewModelSession();
	m_sessionAssetCache.clear();
	m_drawingAddon = false;
	for(auto& [key, profile] : m_profiles) {
		for(auto& slot : profile.slots) {
			slot.model = nullptr;
			slot.lastAdvancedFrame = -1;
			slot.creationAttempted = false;
			slot.parentBone = -1;
		}
	}
}

void ViewModelAddonManager::ReleaseAttachmentEntities() {
	for(auto& [key, profile] : m_profiles) {
		for(auto& slot : profile.slots) {
			F::ViewModelAttachmentEntityBridge.Release(slot.entity);
			slot.lastAdvancedFrame = -1;
			slot.creationAttempted = false;
			slot.rootTransformFailureReported = false;
			slot.drawSubmissionReported = false;
			slot.idleSequence = -1;
			slot.idleAdsSequence = -1;
			slot.addonRootBone = -1;
			slot.adsBone = -1;
			slot.selectedSequence = -1;
			slot.scopeMetadataResolved = false;
			slot.scopeMetadataFailureReported = false;
			slot.rootToCameraLocatorPose =
				F::ViewModelCameraTransform::IdentityPose();
			slot.cameraLocatorAttempted = false;
			slot.cameraLocatorResolved = false;
			slot.cameraLocatorFailureReported = false;
		}
	}
}

void ViewModelAddonManager::ReleaseActiveViewModelSession() {
	ClearScopeAddonRuntimeState();
	ReleaseAttachmentEntities();
	m_cachedLookupModel = nullptr;
	m_cachedLookupWeaponId = -1;
	m_cachedActiveProfile = nullptr;
	m_cachedParentModel = nullptr;
	m_cachedParentProfile = nullptr;
}

void ViewModelAddonManager::InvalidateScopeAddonPose() {
	m_scopeRuntime = {};
}

void ViewModelAddonManager::BuildValidatedProfiles(bool refreshCatalog) {
	ResetTransientState();
	m_profiles.clear();
	m_originalAssetIds.clear();
	const auto& profiles = F::ViewModelAddonConfigMgr.Profiles();
	if(profiles.empty()) {
		m_status = "无已保存配置";
		return;
	}
	if(refreshCatalog) F::ViewModelAddonCatalogMgr.Refresh(false);
	for(const auto& source : profiles) {
		if(!ViewModelAddonSupportsWeapon(source.weaponId)) continue;
		ResolvedProfile resolved;
		resolved.weaponId = source.weaponId;
		resolved.assetId = source.viewModelAssetId;
		resolved.sourceModel = ToLowerModelPath(source.sourceModel);
		int resolvedScopeCount = 0;
		for(const auto& configuredSlot : source.slots) {
			const auto* entry = F::ViewModelAddonCatalogMgr.FindReadyById(configuredSlot.addonId);
			if(!entry || !IsSupportedViewModelAddonType(entry->type)
					|| !ViewModelAddonTypeAllowedForWeapon(source.weaponId, entry->type)
					|| "sha256:" + entry->mdlSha256 != configuredSlot.addonMdlSha256) continue;
			if(ViewModelAddonIsScope(entry->type)) ++resolvedScopeCount;
		}
		for(const auto& configuredSlot : source.slots) {
			if(!configuredSlot.enabled) continue;
			const auto* entry = F::ViewModelAddonCatalogMgr.FindReadyById(configuredSlot.addonId);
			if(!entry || !IsSupportedViewModelAddonType(entry->type)
					|| !ViewModelAddonTypeAllowedForWeapon(source.weaponId, entry->type)
					|| !F::ViewModelAttachmentEntityBridge.Available()
					|| "sha256:" + entry->mdlSha256 != configuredSlot.addonMdlSha256
					|| (ViewModelAddonIsScope(entry->type) && resolvedScopeCount > 1)) continue;
			ViewModelAddonSlotConfig runtimeSlot = configuredSlot;
			if(entry->type == ViewModelAddonType::Jiggle) runtimeSlot.scale = 1.0f;
			resolved.slots.push_back({std::move(runtimeSlot), entry->mdl, entry->type});
		}
		if(!resolved.slots.empty()) {
			m_profiles.emplace(ProfileKey(resolved.weaponId, resolved.assetId), std::move(resolved));
		}
	}
	for(const auto& [key, profile] : m_profiles) {
		if(m_originalAssetIds.count(profile.sourceModel) != 0) continue;
		std::string computed;
		if(HashGameModel(profile.sourceModel, computed)) {
			m_originalAssetIds.emplace(profile.sourceModel, std::move(computed));
		}
	}
	m_status = "已验证 " + std::to_string(m_profiles.size()) + " 个配置";
	if(G::Vars.viewModelAddonLog)
		spdlog::info("[ViewModelAddon] {}", m_status);
}

bool ViewModelAddonManager::SetRuntimeEnabled(bool enabled) {
	if(enabled == G::Vars.viewModelAddonEnabled) return true;
	nlohmann::json document = NecolaConfig::LoadConfig();
	if(!document.is_object()) document = nlohmann::json::object();
	try {
		if(!document.contains("ViewModelAddon")
				|| !document["ViewModelAddon"].is_object()) {
			document["ViewModelAddon"] = nlohmann::json::object();
		}
		document["ViewModelAddon"]["Enabled"] = enabled;
	} catch(...) {
		return false;
	}
	if(!NecolaConfig::SaveConfig(document)) return false;
	G::Vars.viewModelAddonEnabled = enabled;
	if(enabled) {
		if(!F::ViewModelAttachmentEntityBridge.Available())
			F::ViewModelAttachmentEntityBridge.Initialize();
		m_initialized = true;
		BuildValidatedProfiles(true);
	} else {
		ResetTransientState();
		m_profiles.clear();
		m_originalAssetIds.clear();
		m_status = "运行时已关闭";
	}
	return true;
}

void ViewModelAddonManager::ReloadFromCurrentCatalog() {
	if(RuntimeEnabled()) BuildValidatedProfiles(false);
}

bool ViewModelAddonManager::TryGetCurrentScopeAddonPose(C_BaseViewModel* viewModel,
		C_TerrorWeapon* weapon, ViewModelScopeAddonPose& pose) const {
	pose = {};
	if(!RuntimeEnabled() || !viewModel || !weapon || !m_scopeRuntime.valid
			|| !m_cachedActiveProfile
			|| m_scopeRuntime.pose.weaponEntityIndex != weapon->entindex()
			|| m_scopeRuntime.pose.viewModelEntityIndex != viewModel->entindex()
			|| m_scopeRuntime.pose.weaponEntity != weapon
			|| m_scopeRuntime.pose.viewModelEntity != viewModel
			|| m_scopeRuntime.pose.viewModelModel != viewModel->GetModel()
			|| !m_scopeRuntime.pose.attachmentEntity
			|| m_scopeRuntime.pose.profileIdentity != m_cachedActiveProfile
			|| !IsValidCameraBackwardDistance(
				m_scopeRuntime.pose.cameraBackwardDistance)
			|| !F::ViewModelCameraTransform::IsFinitePose(
				m_scopeRuntime.pose.rootToCameraLocatorPose)) return false;
	pose = m_scopeRuntime.pose;
	return true;
}

bool ViewModelAddonManager::BeginModeCCalibration(
		const ViewModelScopeAddonPose& pose) {
	CancelModeCCalibration();
	if(!m_scopeRuntime.valid || !m_cachedActiveProfile
			|| pose.weaponEntityIndex != m_scopeRuntime.pose.weaponEntityIndex
			|| pose.viewModelEntityIndex != m_scopeRuntime.pose.viewModelEntityIndex
			|| pose.weaponEntity != m_scopeRuntime.pose.weaponEntity
			|| pose.viewModelEntity != m_scopeRuntime.pose.viewModelEntity
			|| pose.viewModelModel != m_scopeRuntime.pose.viewModelModel
			|| pose.attachmentEntity != m_scopeRuntime.pose.attachmentEntity
			|| pose.profileIdentity != m_cachedActiveProfile
			|| pose.cameraBackwardDistance
				!= m_scopeRuntime.pose.cameraBackwardDistance
			|| !IsValidCameraBackwardDistance(pose.cameraBackwardDistance)
			|| !F::ViewModelCameraTransform::IsFinitePose(
				pose.rootToCameraLocatorPose)) return false;
	m_modeCCalibration.poseIdentity = pose;
	m_modeCCalibration.requested = true;
	return true;
}

bool ViewModelAddonManager::CaptureModeCCameraSample(C_BasePlayer* player,
		const Vector& rawOrigin, const Vector& rawAngles,
		const Vector& appliedDiagnosticWorldOffset) {
	if(!m_modeCCalibration.requested || m_modeCCalibration.targetReady
			|| F::AdsMgr.GetModeCPhase()
				!= F::AdsSupport::AdsModeCPhase::Calibrating
			|| !player || !I::EngineClient || !I::ClientEntityList || !I::GlobalVars
			|| !IsFiniteVector(rawOrigin) || !IsFiniteVector(rawAngles)
			|| !IsFiniteVector(appliedDiagnosticWorldOffset)) return false;
	auto* localEntity = I::ClientEntityList->GetClientEntity(
		I::EngineClient->GetLocalPlayer());
	if(!localEntity || localEntity->As<C_BasePlayer*>() != player) return false;
	F::ViewModelCameraPose rawCameraWorld{};
	if(!F::ViewModelCameraTransform::CameraWorldPose(
			rawOrigin, rawAngles, rawCameraWorld)) return false;
	const bool firstSample = !m_modeCCalibration.cameraSampleReady;
	m_modeCCalibration.rawCameraWorld = rawCameraWorld;
	m_modeCCalibration.appliedDiagnosticWorldOffset = appliedDiagnosticWorldOffset;
	m_modeCCalibration.cameraFrame = I::GlobalVars->framecount;
	m_modeCCalibration.cameraSampleReady = true;
	if(firstSample && G::Vars.adsModeCLog) {
		spdlog::info("[ADS C] calibration camera captured frame={} "
			"origin=[{:.3f},{:.3f},{:.3f}] diagnostic=[{:.3f},{:.3f},{:.3f}]",
			m_modeCCalibration.cameraFrame, rawOrigin.x, rawOrigin.y, rawOrigin.z,
			appliedDiagnosticWorldOffset.x, appliedDiagnosticWorldOffset.y,
			appliedDiagnosticWorldOffset.z);
	}
	return true;
}

bool ViewModelAddonManager::CaptureModeCVerificationCamera(C_BasePlayer* player,
		const Vector& rawOrigin, const Vector& rawAngles) {
	if(!G::Vars.adsModeCLog || !m_modeCVerificationPending
			|| m_modeCVerificationReported || !player || !I::EngineClient
			|| !I::ClientEntityList || !I::GlobalVars
			|| F::AdsMgr.GetModeCPhase() != F::AdsSupport::AdsModeCPhase::Active)
		return false;
	auto* localEntity = I::ClientEntityList->GetClientEntity(
		I::EngineClient->GetLocalPlayer());
	if(!localEntity || localEntity->As<C_BasePlayer*>() != player) return false;
	F::ViewModelCameraPose rawCameraWorld{};
	if(!F::ViewModelCameraTransform::CameraWorldPose(
			rawOrigin, rawAngles, rawCameraWorld)) return false;
	m_modeCVerificationCameraWorld = rawCameraWorld;
	m_modeCVerificationFrame = I::GlobalVars->framecount;
	m_modeCVerificationSampleReady = true;
	return true;
}

bool ViewModelAddonManager::TryConsumeModeCCalibrationTarget(
		C_BaseViewModel* viewModel, C_TerrorWeapon* weapon,
		F::ViewModelCameraPose& target) {
	target = F::ViewModelCameraTransform::IdentityPose();
	const auto& pose = m_modeCCalibration.poseIdentity;
	if(!m_modeCCalibration.targetReady || !viewModel || !weapon
			|| pose.weaponEntityIndex != weapon->entindex()
			|| pose.viewModelEntityIndex != viewModel->entindex()
			|| pose.weaponEntity != weapon || pose.viewModelEntity != viewModel
			|| pose.viewModelModel != viewModel->GetModel()
			|| pose.attachmentEntity != m_scopeRuntime.pose.attachmentEntity
			|| pose.profileIdentity != m_cachedActiveProfile
			|| pose.cameraBackwardDistance
				!= m_scopeRuntime.pose.cameraBackwardDistance
			|| !F::ViewModelCameraTransform::IsFinitePose(
				m_modeCCalibration.pendingTarget)) return false;
	target = m_modeCCalibration.pendingTarget;
	m_modeCCalibration.targetReady = false;
	m_modeCCalibration.cameraSampleReady = false;
	ArmModeCVerification();
	return true;
}

void ViewModelAddonManager::ArmModeCVerification() {
	m_modeCVerificationPending = true;
	m_modeCVerificationSampleReady = false;
	m_modeCVerificationReported = false;
}

void ViewModelAddonManager::CancelModeCCalibration() {
	m_modeCCalibration = ModeCCalibrationState{};
	m_modeCVerificationCameraWorld = F::ViewModelCameraTransform::IdentityPose();
	m_modeCVerificationFrame = -1;
	m_modeCVerificationPending = false;
	m_modeCVerificationSampleReady = false;
	m_modeCVerificationReported = false;
}

void ViewModelAddonManager::SetScopeAddonAdsActive(bool active) {
	m_scopeAddonAdsActive = active;
}

void ViewModelAddonManager::SetScopeAddonModeCSessionActive(bool active) {
	m_scopeModeCSessionActive = active;
}

void ViewModelAddonManager::ClearScopeAddonRuntimeState() {
	m_scopeAddonAdsActive = false;
	m_scopeModeCSessionActive = false;
	CancelModeCCalibration();
	InvalidateScopeAddonPose();
	F::AdsMgr.OnScopeAddonRuntimeCleared();
}

bool ViewModelAddonManager::ResolveCurrentContext(
		CurrentViewModelAddonContext& context, std::string& error) {
	context = {};
	error.clear();
	if(!I::EngineClient || !I::ClientEntityList || !I::ModelInfo
			|| !I::EngineClient->IsConnected() || !I::EngineClient->IsInGame()) {
		error = "not currently in game";
		return false;
	}
	auto* localEntity = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer());
	auto* local = localEntity ? localEntity->As<C_TerrorPlayer*>() : nullptr;
	auto* viewModelEntity = local ? local->m_hViewModel().Get() : nullptr;
	auto* viewModel = viewModelEntity ? viewModelEntity->As<C_BaseViewModel*>() : nullptr;
	auto* weaponEntity = viewModel ? viewModel->m_hWeapon().Get() : nullptr;
	auto* weapon = weaponEntity ? weaponEntity->As<C_TerrorWeapon*>() : nullptr;
	if(!local || local->deadflag() || local->m_iObserverMode() != 0
			|| !viewModel || !weapon) {
		error = "local player, ViewModel, or weapon is unavailable";
		return false;
	}
	const int weaponId = weapon->GetWeaponID();
	if(!ViewModelAddonSupportsWeapon(weaponId)) {
		error = "the current item is not supported by the ViewModel addon editor";
		return false;
	}
	const model_t* model = I::ModelInfo->GetModel(viewModel->m_nModelIndex());
	const char* visibleName = model ? I::ModelInfo->GetModelName(model) : nullptr;
	studiohdr_t* header = model ? I::ModelInfo->GetStudiomodel(model) : nullptr;
	if(!visibleName || !visibleName[0] || !header || header->numbones <= 0) {
		error = "current ViewModel model or bone hierarchy is unavailable";
		return false;
	}

	context.weapon = weapon;
	context.viewModel = viewModel;
	context.model = model;
	context.weaponId = weaponId;
	context.skin = viewModel->m_nSkin();
	context.body = viewModel->m_nBody();
	context.visibleModel = ToLowerModelPath(visibleName);
	context.sourceModel = context.visibleModel;

	ViewModelIdentityRecord identity;
	if(F::Polymorphism.TryGetViewModelIdentity(context.visibleModel, identity)) {
		context.sourceModel = identity.sourceModel;
		context.viewModelAssetId = identity.viewModelAssetId;
	} else {
		const auto cached = m_sessionAssetCache.find(context.visibleModel);
		if(cached != m_sessionAssetCache.end()) {
			context.viewModelAssetId = cached->second;
		} else {
			std::string assetId;
			if(!HashGameModel(context.sourceModel, assetId)) {
				error = "could not calculate stable ViewModel identity";
				context = {};
				return false;
			}
			context.viewModelAssetId = assetId;
			// The editor re-resolves this identity while painting. Cache the one
			// opening-time file hash so that no filesystem work enters that path.
			m_sessionAssetCache.emplace(context.visibleModel, std::move(assetId));
		}
	}
	return true;
}

bool ViewModelAddonManager::AttachToCurrentLeftThumbTip(
		const std::string& addonId, std::string& result) {
	result.clear();
	const auto* entry = F::ViewModelAddonCatalogMgr.FindReadyById(addonId);
	if(!entry || !IsSupportedViewModelAddonType(entry->type)) {
		result = "挂件不是已验证的 type 1/type 2/type 3/type 4";
		return false;
	}
	if(!F::ViewModelAttachmentEntityBridge.Available()) {
		result = "ViewModel 挂件实体桥不可用，本次会话已关闭挂件渲染";
		return false;
	}
	if(!I::EngineClient || !I::ClientEntityList || !I::ModelInfo
			|| !I::EngineClient->IsConnected() || !I::EngineClient->IsInGame()) {
		result = "当前不在游戏中";
		return false;
	}
	auto* localEntity = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer());
	auto* local = localEntity ? localEntity->As<C_TerrorPlayer*>() : nullptr;
	auto* viewModelEntity = local ? local->m_hViewModel().Get() : nullptr;
	auto* viewModel = viewModelEntity ? viewModelEntity->As<C_BaseViewModel*>() : nullptr;
	auto* weaponEntity = viewModel ? viewModel->m_hWeapon().Get() : nullptr;
	auto* weapon = weaponEntity ? weaponEntity->As<C_TerrorWeapon*>() : nullptr;
	if(!local || local->deadflag() || !viewModel || !weapon) {
		result = "当前本地 ViewModel 或武器不可用";
		return false;
	}
	const int weaponId = weapon->GetWeaponID();
	if(!ViewModelAddonSupportsWeapon(weaponId)) {
		result = "当前武器不支持 ViewModel 挂件";
		return false;
	}
	if(!ViewModelAddonTypeAllowedForWeapon(weaponId, entry->type)) {
		result = "type 4 瞄准镜挂件不支持近战武器";
		return false;
	}
	const model_t* model = I::ModelInfo->GetModel(viewModel->m_nModelIndex());
	const char* visibleName = model ? I::ModelInfo->GetModelName(model) : nullptr;
	studiohdr_t* header = model ? I::ModelInfo->GetStudiomodel(model) : nullptr;
	if(!visibleName || !visibleName[0] || !header || header->numbones <= 0) {
		result = "当前 ViewModel 的模型或骨骼不可用";
		return false;
	}
	std::string leftThumbTipBoneName;
	int leftThumbTipBoneIndex = -1;
	for(int index = 0; index < header->numbones; ++index) {
		std::string boneName;
		if(ViewModelAddonModelAccess::CopyUsableBoneName(header, index, boneName)
				&& EqualsAsciiCaseInsensitive(boneName.c_str(), LEFT_THUMB_TIP_BONE_NAME)) {
			leftThumbTipBoneName = std::move(boneName);
			leftThumbTipBoneIndex = index;
			break;
		}
	}
	if(leftThumbTipBoneName.empty()) {
		result = "当前 ViewModel 不包含左手拇指末端骨骼 "
			+ std::string(LEFT_THUMB_TIP_BONE_NAME);
		return false;
	}

	const std::string generatedOrOriginal = ToLowerModelPath(visibleName);
	std::string sourceModel = generatedOrOriginal;
	std::string assetId;
	ViewModelIdentityRecord identity;
	if(F::Polymorphism.TryGetViewModelIdentity(generatedOrOriginal, identity)) {
		sourceModel = identity.sourceModel;
		assetId = identity.viewModelAssetId;
	} else if(!HashGameModel(sourceModel, assetId)) {
		result = "无法计算当前原版 ViewModel 的稳定身份";
		return false;
	}

	ViewModelAddonProfile profile;
	if(const auto* existing = F::ViewModelAddonConfigMgr.Find(weaponId, assetId)) {
		profile = *existing;
	} else {
		profile.weaponId = weaponId;
		profile.viewModelAssetId = assetId;
		profile.sourceModel = sourceModel;
	}
	ViewModelAddonSlotConfig slot;
	slot.addonId = entry->id;
	slot.addonMdlSha256 = "sha256:" + entry->mdlSha256;
	slot.parentBone = leftThumbTipBoneName;
	slot.parentIndex = leftThumbTipBoneIndex;
	slot.localPosition.z = THUMB_PREVIEW_OFFSET_Z;
	slot.localAngles = DefaultViewModelAddonLocalAngles();
	auto found = std::find_if(profile.slots.begin(), profile.slots.end(), [&](const auto& current) {
		return current.addonId == slot.addonId;
	});
	if(found == profile.slots.end()) {
		if(profile.slots.size() >= ViewModelAddonConfig::MAX_SLOTS_PER_PROFILE) {
			result = "当前 profile 已达到 8 个挂件上限";
			return false;
		}
		if(ViewModelAddonIsScope(entry->type)) {
			int existingScopeCount = 0;
			for(const auto& current : profile.slots) {
				const auto* currentEntry = F::ViewModelAddonCatalogMgr.FindReadyById(current.addonId);
				if(currentEntry && ViewModelAddonIsScope(currentEntry->type)
						&& current.addonMdlSha256 == "sha256:" + currentEntry->mdlSha256) {
					++existingScopeCount;
				}
			}
			if(existingScopeCount > 0) {
				result = "每个 ViewModel 只能配置一个瞄准镜挂件";
				return false;
			}
		}
		profile.slots.push_back(std::move(slot));
	} else {
		*found = std::move(slot);
	}
	if(!F::ViewModelAddonConfigMgr.CommitProfile(std::move(profile))) {
		result = "保存稳定 profile 失败: " + F::ViewModelAddonConfigMgr.LastError();
		return false;
	}
	if(RuntimeEnabled()) BuildValidatedProfiles(false);
	result = "已保存 type " + std::to_string(static_cast<int>(entry->type))
		+ " 挂件到左手拇指末端骨骼 " + leftThumbTipBoneName
		+ "，局部 Z 偏移 +" + std::to_string(THUMB_PREVIEW_OFFSET_Z);
	m_status = result;
	return true;
}

bool ViewModelAddonManager::RuntimeEnabled() const {
	return G::Vars.viewModelAddonEnabled;
}

const std::string* ViewModelAddonManager::ResolveCurrentAssetId(const std::string& modelPath) {
	const std::string normalized = ToLowerModelPath(modelPath);
	const auto original = m_originalAssetIds.find(normalized);
	if(original != m_originalAssetIds.end()) return &original->second;
	const auto cached = m_sessionAssetCache.find(normalized);
	if(cached != m_sessionAssetCache.end()) return &cached->second;
	std::string assetId;
	if(!F::Polymorphism.TryGetViewModelAssetId(normalized, assetId)) return nullptr;
	return &m_sessionAssetCache.emplace(normalized, std::move(assetId)).first->second;
}

ViewModelAddonManager::ResolvedProfile* ViewModelAddonManager::ResolveProfile(
		int weaponId, const std::string& assetId) {
	const auto found = m_profiles.find(ProfileKey(weaponId, assetId));
	return found == m_profiles.end() ? nullptr : &found->second;
}

void ViewModelAddonManager::DrawForViewModel(const DrawModelState_t& state,
		const ModelRenderInfo_t& info, matrix3x4_t* parentBoneToWorld) {
	if(m_drawingAddon) return;
	if(!m_initialized || !RuntimeEnabled() || m_profiles.empty()
			|| !I::EngineClient || !I::ClientEntityList || !I::ModelInfo || !I::ModelRender
			|| !I::EngineClient->IsInGame()) {
		if(m_scopeModeCSessionActive) ClearScopeAddonRuntimeState();
		return;
	}
	if(!state.m_pRenderable || !info.pModel || info.entity_index < 0) return;
	auto* localEntity = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer());
	auto* local = localEntity ? localEntity->As<C_TerrorPlayer*>() : nullptr;
	if(!local || local->deadflag()) {
		if(m_cachedLookupModel || m_cachedActiveProfile || m_scopeModeCSessionActive)
			ReleaseActiveViewModelSession();
		return;
	}
	auto* viewModelEntity = local->m_hViewModel().Get();
	auto* viewModel = viewModelEntity ? viewModelEntity->As<C_BaseViewModel*>() : nullptr;
	if(!viewModel) {
		if(m_cachedLookupModel || m_cachedActiveProfile || m_scopeModeCSessionActive)
			ReleaseActiveViewModelSession();
		return;
	}
	if(viewModel->entindex() != info.entity_index) return;
	if(!state.m_pStudioHdr) {
		if(m_scopeModeCSessionActive) ClearScopeAddonRuntimeState();
		return;
	}
	auto* weaponEntity = viewModel->m_hWeapon().Get();
	auto* weapon = weaponEntity ? weaponEntity->As<C_TerrorWeapon*>() : nullptr;
	if(!weapon) {
		if(m_cachedLookupModel || m_cachedActiveProfile || m_scopeModeCSessionActive)
			ReleaseActiveViewModelSession();
		return;
	}
	const int weaponId = weapon->GetWeaponID();
	ResolvedProfile* profile = nullptr;
	if(m_cachedLookupModel == info.pModel && m_cachedLookupWeaponId == weaponId) {
		profile = m_cachedActiveProfile;
	} else {
		// Animated client entities belong to one concrete ViewModel/profile
		// session. Release before resolving a different weapon or model.
		ReleaseActiveViewModelSession();
		m_cachedLookupModel = info.pModel;
		m_cachedLookupWeaponId = weaponId;
		m_cachedActiveProfile = nullptr;
		const char* modelName = I::ModelInfo->GetModelName(info.pModel);
		if(modelName && modelName[0]) {
			const std::string* assetId = ResolveCurrentAssetId(modelName);
			if(assetId) m_cachedActiveProfile = ResolveProfile(weaponId, *assetId);
		}
		profile = m_cachedActiveProfile;
	}
	if(!profile) {
		if(m_scopeModeCSessionActive) ClearScopeAddonRuntimeState();
		return;
	}
	InvalidateScopeAddonPose();
	const studiohdr_t* studio = I::ModelInfo->GetStudiomodel(info.pModel);
	if(!studio) {
		if(m_scopeModeCSessionActive) ClearScopeAddonRuntimeState();
		return;
	}

	matrix3x4_t fallbackBones[MAX_PARENT_BONES];
	if(!parentBoneToWorld) {
		if(!state.m_pRenderable->SetupBones(fallbackBones, MAX_PARENT_BONES,
				BONE_USED_BY_ANYTHING, I::GlobalVars ? I::GlobalVars->curtime : 0.0f)) {
			if(m_scopeModeCSessionActive) ClearScopeAddonRuntimeState();
			return;
		}
		parentBoneToWorld = fallbackBones;
	}
	if(m_cachedParentModel != info.pModel || m_cachedParentProfile != profile) {
		m_cachedParentModel = info.pModel;
		m_cachedParentProfile = profile;
		for(auto& slot : profile->slots) {
			slot.parentBone = -1;
			if(!slot.config.parentBone.empty()) {
				for(int index = 0; index < studio->numbones && index < MAX_PARENT_BONES; ++index) {
					std::string boneName;
					if(ViewModelAddonModelAccess::CopyUsableBoneName(studio, index, boneName)
							&& boneName == slot.config.parentBone) {
						slot.parentBone = index;
						break;
					}
				}
			} else if(slot.config.parentIndex >= 0
					&& slot.config.parentIndex < studio->numbones
					&& slot.config.parentIndex < MAX_PARENT_BONES) {
				slot.parentBone = slot.config.parentIndex;
			}
		}
	}

	m_drawingAddon = true;
	for(auto& slot : profile->slots) {
		const bool scopeSlot = ViewModelAddonIsScope(slot.type);
		if(slot.parentBone < 0 || slot.parentBone >= studio->numbones) {
			if(scopeSlot && m_scopeModeCSessionActive) ClearScopeAddonRuntimeState();
			continue;
		}
		if(!slot.model) slot.model = I::ModelInfo->FindOrLoadModel(slot.mdl.c_str());
		if(!slot.model || I::ModelInfo->GetModelType(slot.model) != mod_studio) {
			if(scopeSlot && m_scopeModeCSessionActive) ClearScopeAddonRuntimeState();
			continue;
		}
		matrix3x4_t rootTransform;
		BuildRuntimeAttachmentRoot(parentBoneToWorld[slot.parentBone],
			slot.config.localAngles, slot.config.localPosition, rootTransform);

		if(!F::ViewModelAttachmentEntityBridge.Available()) {
			if(scopeSlot && m_scopeModeCSessionActive) ClearScopeAddonRuntimeState();
			continue;
		}
		if(!slot.entity && !slot.creationAttempted) {
			slot.creationAttempted = true;
			std::string error;
			const float entityScale = ResolveRuntimeEntityScale(
				slot.type, slot.model, slot.config.scale);
			slot.entity = F::ViewModelAttachmentEntityBridge.Create(
				slot.model, entityScale, error);
			if(!slot.entity) {
				if(G::Vars.viewModelAddonLog) {
					spdlog::warn("[ViewModelAddon] Type {} '{}' disabled for the current "
						"ViewModel session: {}", static_cast<int>(slot.type),
						slot.config.addonId, error);
				}
				if(scopeSlot && m_scopeModeCSessionActive)
					ClearScopeAddonRuntimeState();
				continue;
			}
			if(G::Vars.viewModelAddonLog) {
				spdlog::info("[ViewModelAddon] Type {} '{}' entity created for model '{}'",
					static_cast<int>(slot.type), slot.config.addonId, slot.mdl);
			}
		}
		if(!slot.entity
				|| (ViewModelAddonAdvancesAnimation(slot.type) && !I::GlobalVars)) {
			if(scopeSlot && m_scopeModeCSessionActive) ClearScopeAddonRuntimeState();
			continue;
		}
		if(scopeSlot && !slot.scopeMetadataResolved) {
			slot.idleSequence = slot.entity->LookupSequence("idle");
			slot.idleAdsSequence = slot.entity->LookupSequence("idle_ads");
			slot.addonRootBone = -1;
			slot.adsBone = -1;
			const studiohdr_t* addonStudio = I::ModelInfo->GetStudiomodel(slot.model);
			if(addonStudio) {
				for(int index = 0; index < addonStudio->numbones; ++index) {
					std::string boneName;
					if(!ViewModelAddonModelAccess::CopyUsableBoneName(
							addonStudio, index, boneName)) continue;
					if(EqualsAsciiCaseInsensitive(boneName.c_str(), "ncl_addon_root")) {
						slot.addonRootBone = index;
					} else if(EqualsAsciiCaseInsensitive(boneName.c_str(), "ncl_addon_ads")) {
						slot.adsBone = index;
					}
					if(slot.addonRootBone >= 0 && slot.adsBone >= 0) break;
				}
			}
			if(slot.idleSequence < 0 || slot.idleAdsSequence < 0
					|| slot.addonRootBone < 0 || slot.adsBone < 0) {
				if(!slot.scopeMetadataFailureReported && G::Vars.viewModelAddonLog) {
					spdlog::warn("[ViewModelAddon] Type 4 '{}' disabled for the current "
						"ViewModel session: missing idle, idle_ads, ncl_addon_root, "
						"or ncl_addon_ads",
						slot.config.addonId);
				}
				slot.scopeMetadataFailureReported = true;
				if(m_scopeModeCSessionActive) ClearScopeAddonRuntimeState();
				continue;
			}
			slot.scopeMetadataResolved = true;
		}
		if(scopeSlot
				&& !F::ViewModelAttachmentEntityBridge.SetLoopSequence(slot.entity,
					m_scopeAddonAdsActive ? slot.idleAdsSequence : slot.idleSequence,
					slot.selectedSequence)) {
			if(!slot.scopeMetadataFailureReported && G::Vars.viewModelAddonLog) {
				spdlog::warn("[ViewModelAddon] Type 4 '{}' could not select its loop sequence",
					slot.config.addonId);
			}
			slot.scopeMetadataFailureReported = true;
			if(m_scopeModeCSessionActive) ClearScopeAddonRuntimeState();
			continue;
		}
		const bool captureCameraLocator = scopeSlot && slot.scopeMetadataResolved
			&& !slot.cameraLocatorAttempted;
		const bool reportFirstDraw = !slot.drawSubmissionReported;

		Vector rootOrigin{rootTransform[0][3], rootTransform[1][3], rootTransform[2][3]};
		Vector rootAngles{};
		MatrixAngles(rootTransform, rootAngles);
		if(!F::ViewModelAttachmentEntityBridge.SetRootOrigin(
				slot.entity, rootOrigin)) {
			if(!slot.rootTransformFailureReported) {
				if(G::Vars.viewModelAddonLog) {
					spdlog::warn("[ViewModelAddon] Type {} '{}' could not apply its root origin",
						static_cast<int>(slot.type), slot.config.addonId);
				}
				slot.rootTransformFailureReported = true;
			}
			if(scopeSlot && m_scopeModeCSessionActive)
				ClearScopeAddonRuntimeState();
			continue;
		}
		if(!F::ViewModelAttachmentEntityBridge.SetRootAngles(
				slot.entity, rootAngles)) {
			if(!slot.rootTransformFailureReported) {
				if(G::Vars.viewModelAddonLog) {
					spdlog::warn("[ViewModelAddon] Type {} '{}' could not apply its root angles",
						static_cast<int>(slot.type), slot.config.addonId);
				}
				slot.rootTransformFailureReported = true;
			}
			if(scopeSlot && m_scopeModeCSessionActive)
				ClearScopeAddonRuntimeState();
			continue;
		}
		// Use the parent ViewModel's lighting sample for every attachment type.
		// This also lets the entity's native model instance perform lighting blend.
		slot.entity->m_hLightingOrigin() = viewModel;
		if(ViewModelAddonAdvancesAnimation(slot.type)
				&& slot.lastAdvancedFrame != I::GlobalVars->framecount) {
			// Sample a new type 4 entity from the authored idle pose at cycle 0.
			// Its native draw initializes the complete engine bone path before the
			// one-time locator query below. Ordinary advancement resumes next frame.
			if(!captureCameraLocator) slot.entity->StudioFrameAdvance();
			slot.lastAdvancedFrame = I::GlobalVars->framecount;
		}

		const int drawResult = F::ViewModelAttachmentEntityBridge.DrawInViewModelPass(
			slot.entity,
			state.m_drawFlags | STUDIO_RENDER | STUDIO_NOSHADOWS);
		if(scopeSlot) {
			if(captureCameraLocator) {
				slot.cameraLocatorAttempted = true;
				matrix3x4_t evaluatedBones[
					ViewModelAddonModelValidator::MAX_DYNAMIC_BONES]{};
				const float unwritten = std::numeric_limits<float>::quiet_NaN();
				const int rootBone = slot.addonRootBone;
				const int adsBone = slot.adsBone;
				const bool boneIndicesValid = rootBone >= 0
					&& rootBone < ViewModelAddonModelValidator::MAX_DYNAMIC_BONES
					&& adsBone >= 0
					&& adsBone < ViewModelAddonModelValidator::MAX_DYNAMIC_BONES;
				if(boneIndicesValid) {
					for(int row = 0; row < 3; ++row) {
						for(int column = 0; column < 4; ++column) {
							evaluatedBones[rootBone][row][column] = unwritten;
							evaluatedBones[adsBone][row][column] = unwritten;
						}
					}
				}
				const bool evaluated = boneIndicesValid
					&& static_cast<IClientRenderable*>(slot.entity)->SetupBones(
						evaluatedBones,
						ViewModelAddonModelValidator::MAX_DYNAMIC_BONES,
						BONE_USED_BY_ANYTHING,
						I::GlobalVars ? I::GlobalVars->curtime : 0.0f);
				std::string locatorError;
				const bool resolvedRootLocal = evaluated
					&& ResolveCameraTransformInBoneRootSpace(
						evaluatedBones[rootBone], evaluatedBones[adsBone],
						slot.rootToCameraLocatorPose, locatorError);
				if(!resolvedRootLocal && locatorError.empty()) {
					locatorError = "real attachment did not produce a usable complete "
						"ncl_addon_root-relative ncl_addon_ads transform";
				}
				slot.cameraLocatorResolved = resolvedRootLocal;
				if(slot.cameraLocatorResolved) {
					if(G::Vars.adsModeCLog) {
						const auto& rootPose = slot.rootToCameraLocatorPose;
						matrix3x4_t rootCameraMatrix{};
						F::ViewModelCameraTransform::MatrixFromPose(
							rootPose, rootCameraMatrix);
						spdlog::info("[ADS C] full root-relative locator addon='{}' "
							"rootPos=[{:.3f},{:.3f},{:.3f}] "
							"rootQuat=[{:.4f},{:.4f},{:.4f},{:.4f}]",
							slot.config.addonId,
							rootPose.position.x, rootPose.position.y, rootPose.position.z,
							rootPose.rotation.x, rootPose.rotation.y,
							rootPose.rotation.z, rootPose.rotation.w);
						spdlog::info("[ADS C] root camera axes "
							"forward=[{:.4f},{:.4f},{:.4f}] "
							"left=[{:.4f},{:.4f},{:.4f}] "
							"up=[{:.4f},{:.4f},{:.4f}]",
							rootCameraMatrix[0][0], rootCameraMatrix[1][0],
							rootCameraMatrix[2][0], rootCameraMatrix[0][1],
							rootCameraMatrix[1][1], rootCameraMatrix[2][1],
							rootCameraMatrix[0][2],
							rootCameraMatrix[1][2], rootCameraMatrix[2][2]);
					}
				} else {
					if(!slot.cameraLocatorFailureReported && G::Vars.adsModeCLog) {
						spdlog::warn("[ADS C] Type 4 '{}' has no usable "
							"camera transform: {}", slot.config.addonId, locatorError);
					}
					slot.cameraLocatorFailureReported = true;
					if(m_scopeModeCSessionActive) ClearScopeAddonRuntimeState();
				}
			}
			if(slot.cameraLocatorResolved) {
				ViewModelScopeAddonPose pose;
				pose.weaponEntityIndex = weapon->entindex();
				pose.viewModelEntityIndex = viewModel->entindex();
				pose.weaponEntity = weapon;
				pose.viewModelEntity = viewModel;
				pose.viewModelModel = info.pModel;
				pose.attachmentEntity = slot.entity;
				pose.profileIdentity = profile;
				pose.rootToCameraLocatorPose = slot.rootToCameraLocatorPose;
				pose.cameraBackwardDistance =
					slot.config.cameraBackwardDistance;
				m_scopeRuntime.pose = pose;
				m_scopeRuntime.valid = true;
				const auto& calibrationIdentity = m_modeCCalibration.poseIdentity;
				const bool calibrationIdentityMatches =
					m_modeCCalibration.requested
					&& calibrationIdentity.weaponEntityIndex == pose.weaponEntityIndex
					&& calibrationIdentity.viewModelEntityIndex == pose.viewModelEntityIndex
					&& calibrationIdentity.weaponEntity == pose.weaponEntity
					&& calibrationIdentity.viewModelEntity == pose.viewModelEntity
					&& calibrationIdentity.viewModelModel == pose.viewModelModel
					&& calibrationIdentity.attachmentEntity == pose.attachmentEntity
					&& calibrationIdentity.profileIdentity == pose.profileIdentity
					&& calibrationIdentity.cameraBackwardDistance
						== pose.cameraBackwardDistance;
				if(calibrationIdentityMatches
						&& m_modeCCalibration.cameraSampleReady && I::GlobalVars
						&& m_modeCCalibration.cameraFrame == I::GlobalVars->framecount) {
					bool calibrated = false;
					std::string calibrationError;
					matrix3x4_t calibrationBones[
						ViewModelAddonModelValidator::MAX_DYNAMIC_BONES]{};
					const bool boneIndicesValid = slot.addonRootBone >= 0
						&& slot.addonRootBone
							< ViewModelAddonModelValidator::MAX_DYNAMIC_BONES
						&& slot.adsBone >= 0
						&& slot.adsBone < ViewModelAddonModelValidator::MAX_DYNAMIC_BONES;
					bool evaluated = false;
					if(boneIndicesValid) {
						const float unwritten = std::numeric_limits<float>::quiet_NaN();
						for(int row = 0; row < 3; ++row) {
							for(int column = 0; column < 4; ++column) {
								calibrationBones[slot.addonRootBone][row][column] = unwritten;
								calibrationBones[slot.adsBone][row][column] = unwritten;
							}
						}
						evaluated = static_cast<IClientRenderable*>(slot.entity)->SetupBones(
							calibrationBones,
							ViewModelAddonModelValidator::MAX_DYNAMIC_BONES,
							BONE_USED_BY_ANYTHING, I::GlobalVars->curtime);
					}
					matrix3x4_t normalizedRoot{};
					F::ViewModelCameraPose locatorWorld{};
					F::ViewModelCameraPose backwardEyeWorld{};
					F::ViewModelCameraPose worldToCamera{};
					F::ViewModelCameraPose cameraToLocator{};
					F::ViewModelCameraPose target{};
					if(!boneIndicesValid) {
						calibrationError = "required type 4 bone index is out of range";
					} else if(!evaluated) {
						calibrationError = "real attachment bone evaluation failed";
					} else if(NormalizeBoneMatrix(calibrationBones[slot.addonRootBone],
							normalizedRoot, calibrationError)
						&& ResolveWorldCameraTransformFromAdsBone(
							calibrationBones[slot.adsBone], locatorWorld, calibrationError)) {
						// normalizedRoot is intentionally validation-only. The camera is defined
						// exclusively by the final ncl_addon_ads world transform.
						// The sampled raw camera precedes the current diagnostic offset. Remove
						// that offset from the drawn bone so both transforms share one frame.
						locatorWorld.position -=
							m_modeCCalibration.appliedDiagnosticWorldOffset;
						backwardEyeWorld = locatorWorld;
						const float backwardDistance =
							calibrationIdentity.cameraBackwardDistance;
						if(backwardDistance > 0.0f) {
							F::ViewModelCameraPose localBackward =
								F::ViewModelCameraTransform::IdentityPose();
							localBackward.position = Vector{-backwardDistance, 0.0f, 0.0f};
							if(!F::ViewModelCameraTransform::Compose(
									locatorWorld, localBackward, backwardEyeWorld)) {
								calibrationError = "camera backward-distance composition failed";
							}
						}
						calibrated = calibrationError.empty()
							&& F::ViewModelCameraTransform::Invert(
								m_modeCCalibration.rawCameraWorld, worldToCamera)
							&& F::ViewModelCameraTransform::Compose(
								worldToCamera, backwardEyeWorld, cameraToLocator)
							&& F::ViewModelCameraTransform::Invert(cameraToLocator, target);
						if(!calibrated && calibrationError.empty())
							calibrationError = "camera calibration pose composition failed";
					}
					if(calibrated) {
						m_modeCCalibration.pendingTarget = target;
						m_modeCCalibration.requested = false;
						m_modeCCalibration.cameraSampleReady = false;
						m_modeCCalibration.targetReady = true;
						if(G::Vars.adsModeCLog) {
							spdlog::info("[ADS C] calibration ready from actual ncl_addon_ads "
								"locatorWorldPos=[{:.3f},{:.3f},{:.3f}] "
								"backwardDistance={:.3f} "
								"locatorWorldQuat=[{:.4f},{:.4f},{:.4f},{:.4f}] "
								"cameraToLocatorPos=[{:.3f},{:.3f},{:.3f}] "
								"cameraToLocatorQuat=[{:.4f},{:.4f},{:.4f},{:.4f}] "
								"targetPos=[{:.3f},{:.3f},{:.3f}] "
								"targetQuat=[{:.4f},{:.4f},{:.4f},{:.4f}]",
								locatorWorld.position.x, locatorWorld.position.y,
								locatorWorld.position.z,
								calibrationIdentity.cameraBackwardDistance,
								locatorWorld.rotation.x,
								locatorWorld.rotation.y, locatorWorld.rotation.z,
								locatorWorld.rotation.w,
								cameraToLocator.position.x,
								cameraToLocator.position.y,
								cameraToLocator.position.z, cameraToLocator.rotation.x,
								cameraToLocator.rotation.y, cameraToLocator.rotation.z,
								cameraToLocator.rotation.w, target.position.x,
								target.position.y, target.position.z, target.rotation.x,
								target.rotation.y, target.rotation.z, target.rotation.w);
						}
					}
					if(!calibrated) {
						if(G::Vars.adsModeCLog) {
							spdlog::warn("[ADS C] full camera calibration failed for '{}': {}",
								slot.config.addonId, calibrationError.empty()
									? "unknown camera transform error" : calibrationError);
						}
						ClearScopeAddonRuntimeState();
					}
				} else if(calibrationIdentityMatches
						&& m_modeCCalibration.cameraSampleReady && I::GlobalVars
						&& m_modeCCalibration.cameraFrame != I::GlobalVars->framecount) {
					if(G::Vars.adsModeCLog) {
						spdlog::warn("[ADS C] calibration camera/draw frame mismatch "
							"cameraFrame={} drawFrame={}",
							m_modeCCalibration.cameraFrame, I::GlobalVars->framecount);
					}
					ClearScopeAddonRuntimeState();
				}
				const bool verifyActualCamera = G::Vars.adsModeCLog
					&& m_modeCVerificationPending && !m_modeCVerificationReported
					&& m_modeCVerificationSampleReady && I::GlobalVars
					&& F::AdsMgr.GetModeCPhase()
						== F::AdsSupport::AdsModeCPhase::Active
					&& m_modeCVerificationFrame == I::GlobalVars->framecount
					&& calibrationIdentity.weaponEntityIndex == pose.weaponEntityIndex
					&& calibrationIdentity.viewModelEntityIndex == pose.viewModelEntityIndex
					&& calibrationIdentity.weaponEntity == pose.weaponEntity
					&& calibrationIdentity.viewModelEntity == pose.viewModelEntity
					&& calibrationIdentity.viewModelModel == pose.viewModelModel
					&& calibrationIdentity.attachmentEntity == pose.attachmentEntity
					&& calibrationIdentity.profileIdentity == pose.profileIdentity
					&& calibrationIdentity.cameraBackwardDistance
						== pose.cameraBackwardDistance;
				if(verifyActualCamera) {
					matrix3x4_t verifiedBones[
						ViewModelAddonModelValidator::MAX_DYNAMIC_BONES]{};
					const bool boneIndicesValid = slot.addonRootBone >= 0
						&& slot.addonRootBone
							< ViewModelAddonModelValidator::MAX_DYNAMIC_BONES
						&& slot.adsBone >= 0
						&& slot.adsBone < ViewModelAddonModelValidator::MAX_DYNAMIC_BONES;
					bool evaluated = false;
					if(boneIndicesValid) {
						const float unwritten = std::numeric_limits<float>::quiet_NaN();
						for(int row = 0; row < 3; ++row) {
							for(int column = 0; column < 4; ++column) {
								verifiedBones[slot.addonRootBone][row][column] = unwritten;
								verifiedBones[slot.adsBone][row][column] = unwritten;
							}
						}
						evaluated = static_cast<IClientRenderable*>(slot.entity)->SetupBones(
							verifiedBones,
							ViewModelAddonModelValidator::MAX_DYNAMIC_BONES,
							BONE_USED_BY_ANYTHING, I::GlobalVars->curtime);
					}
					std::string verificationError;
					matrix3x4_t normalizedRoot{};
					F::ViewModelCameraPose actualCameraWorld{};
					F::ViewModelCameraPose worldToRawCamera{};
					F::ViewModelCameraPose rawToActualCamera{};
					if(!boneIndicesValid)
						verificationError = "required type 4 bone index is out of range";
					else if(!evaluated)
						verificationError = "real attachment bone evaluation failed";
					const bool verified = boneIndicesValid && evaluated
						&& NormalizeBoneMatrix(
							verifiedBones[slot.addonRootBone], normalizedRoot, verificationError)
						&& ResolveWorldCameraTransformFromAdsBone(
							verifiedBones[slot.adsBone], actualCameraWorld, verificationError)
						&& F::ViewModelCameraTransform::Invert(
							m_modeCVerificationCameraWorld, worldToRawCamera)
						&& F::ViewModelCameraTransform::Compose(
							worldToRawCamera, actualCameraWorld, rawToActualCamera);
					if(verified) {
						matrix3x4_t residualMatrix{};
						F::ViewModelCameraTransform::MatrixFromPose(
							rawToActualCamera, residualMatrix);
						const float forwardDot = std::clamp(residualMatrix[0][0], -1.0f, 1.0f);
						const float upDot = std::clamp(residualMatrix[2][2], -1.0f, 1.0f);
						const float forwardAngle = RAD2DEGF(std::acos(forwardDot));
						const float upAngle = RAD2DEGF(std::acos(upDot));
						const float expectedForward =
							calibrationIdentity.cameraBackwardDistance;
						spdlog::info("[ADS C] actual camera residual "
							"position=[forward:{:.3f},right:{:.3f},up:{:.3f}] "
							"expectedForward={:.3f} forwardError={:.3f} "
							"forwardAngle={:.3f} upAngle={:.3f} "
							"liveAnimationDelta=possible",
							rawToActualCamera.position.x, -rawToActualCamera.position.y,
							rawToActualCamera.position.z, expectedForward,
							rawToActualCamera.position.x - expectedForward,
							forwardAngle, upAngle);
					} else {
						spdlog::warn("[ADS C] actual camera verification failed: {}",
							verificationError.empty()
								? "real attachment bone evaluation failed" : verificationError);
					}
					m_modeCVerificationPending = false;
					m_modeCVerificationSampleReady = false;
					m_modeCVerificationReported = true;
				}
			} else if(m_scopeModeCSessionActive) {
				if(G::Vars.adsModeCLog) {
					spdlog::warn("[ADS C] Type 4 '{}' lost its camera locator; "
						"clearing the active Mode C session", slot.config.addonId);
				}
				ClearScopeAddonRuntimeState();
			}
		}
		if(reportFirstDraw && G::Vars.viewModelAddonLog) {
			const std::string parentIdentity = !slot.config.parentBone.empty()
				? slot.config.parentBone
				: "index " + std::to_string(slot.config.parentIndex);
			spdlog::info("[ViewModelAddon] Type {} '{}' completed first entity draw for model '{}' "
				"at parent '{}' with local position [{:.3f}, {:.3f}, {:.3f}] (result={})",
				static_cast<int>(slot.type), slot.config.addonId, slot.mdl,
				parentIdentity,
				slot.config.localPosition.x, slot.config.localPosition.y,
				slot.config.localPosition.z, drawResult);
		}
		if(reportFirstDraw) slot.drawSubmissionReported = true;
	}
	m_drawingAddon = false;
}
