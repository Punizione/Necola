#pragma once

#include "../../../sdk/SDK.h"

#include <cstddef>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

inline Vector DefaultViewModelAddonLocalAngles() {
	return Vector{0.0f, 90.0f, 0.0f};
}

struct ViewModelAddonSlotConfig {
	std::string addonId;
	std::string addonMdlSha256;
	std::string parentBone;
	int parentIndex = -1;
	Vector localPosition{};
	Vector localAngles{};
	float scale = 1.0f;
	float cameraBackwardDistance = 0.0f;
	bool enabled = true;
};

struct ViewModelAddonProfile {
	int weaponId = -1;
	std::string viewModelAssetId;
	std::string sourceModel;
	std::string rigSignature;
	std::vector<ViewModelAddonSlotConfig> slots;
};

class ViewModelAddonConfig {
public:
	static constexpr int SCHEMA_VERSION = 2;
	static constexpr std::size_t MAX_PROFILES = 256;
	static constexpr std::size_t MAX_SLOTS_PER_PROFILE = 8;
	static constexpr int MAX_PARENT_BONES = 128;
	static constexpr int POSITION_DECIMAL_PLACES = 6;
	static constexpr int SCALE_DECIMAL_PLACES = 4;
	static constexpr int CAMERA_DISTANCE_DECIMAL_PLACES = 3;
	static constexpr float MIN_SCALE = 0.01f;
	static constexpr float MAX_SCALE = 4.0f;
	static constexpr float MIN_CAMERA_BACKWARD_DISTANCE = 0.0f;
	static constexpr float MAX_CAMERA_BACKWARD_DISTANCE = 64.0f;

	static float QuantizePositionComponent(float value);
	static float QuantizeScale(float value);
	static float QuantizeCameraBackwardDistance(float value);
	static void NormalizeSlotPrecision(ViewModelAddonSlotConfig& slot);

	bool Load(std::optional<bool>* legacyRuntimeEnabled = nullptr);
	bool Save() const;
	void Clear();

	const ViewModelAddonProfile* Find(int weaponId, const std::string& viewModelAssetId) const;
	ViewModelAddonProfile* FindMutable(int weaponId, const std::string& viewModelAssetId);
	bool Upsert(ViewModelAddonProfile profile);
	bool Remove(int weaponId, const std::string& viewModelAssetId);
	bool CommitProfile(ViewModelAddonProfile profile);
	bool CommitProfileRemoval(int weaponId, const std::string& viewModelAssetId);

	const std::vector<ViewModelAddonProfile>& Profiles() const { return m_profiles; }
	const std::string& LastError() const { return m_lastError; }

private:
	static std::string MakeKey(int weaponId, const std::string& viewModelAssetId);
	void RebuildIndex();

	std::vector<ViewModelAddonProfile> m_profiles;
	std::unordered_map<std::string, std::size_t> m_index;
	mutable std::string m_lastError;
};

namespace F { inline ViewModelAddonConfig ViewModelAddonConfigMgr; }
