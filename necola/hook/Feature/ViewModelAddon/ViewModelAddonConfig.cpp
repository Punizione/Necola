#include "ViewModelAddonConfig.h"

#include "../../Vars.h"
#include "../../../sdk/utils/ModelIdentity.h"

#include <Windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <set>

#include <spdlog/spdlog.h>

namespace {

constexpr const char* CONFIG_DIRECTORY = "necola";
constexpr const char* CONFIG_PATH = "necola\\ViewModelAddons.json";
constexpr const char* TEMP_PATH = "necola\\ViewModelAddons.json.tmp";
constexpr std::uintmax_t MAX_CONFIG_BYTES = 512u * 1024u;

float QuantizeDecimal(float value, double factor) {
	if(!std::isfinite(value)) return value;
	const double rounded = std::round(static_cast<double>(value) * factor) / factor;
	const float result = static_cast<float>(rounded);
	return result == -0.0f ? 0.0f : result;
}

bool IsFiniteVector(const Vector& value) {
	return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

bool ReadVector(const nlohmann::json& value, Vector& result) {
	if(!value.is_array() || value.size() != 3) return false;
	for(std::size_t index = 0; index < 3; ++index) {
		if(!value[index].is_number()) return false;
		const double component = value[index].get<double>();
		if(!std::isfinite(component)
				|| component < -(std::numeric_limits<float>::max)()
				|| component > (std::numeric_limits<float>::max)()) return false;
		result[static_cast<int>(index)] = static_cast<float>(component);
	}
	return IsFiniteVector(result);
}

nlohmann::json WriteVector(const Vector& value) {
	return nlohmann::json::array({value.x, value.y, value.z});
}

bool IsValidAddonId(const std::string& value) {
	if(value.empty() || value.size() > 96) return false;
	for(std::size_t index = 0; index < value.size(); ++index) {
		const unsigned char c = static_cast<unsigned char>(value[index]);
		const bool valid = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')
			|| c == '.' || c == '_' || c == '-';
		if(!valid) return false;
		if((index == 0 || index + 1 == value.size())
				&& !((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))) return false;
	}
	return true;
}

bool IsValidBoneName(const std::string& value) {
	if(value.empty() || value.size() > 128) return false;
	return std::all_of(value.begin(), value.end(), [](unsigned char c) {
		return c >= 0x20 && c < 0x7f;
	});
}

bool NormalizeModelPath(std::string& value) {
	if(value.empty() || value.size() > 259) return false;
	std::replace(value.begin(), value.end(), '\\', '/');
	std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
		return static_cast<char>(std::tolower(c));
	});
	if(value.rfind("models/", 0) != 0 || value.find(':') != std::string::npos
			|| value.find("//") != std::string::npos || value.find("..") != std::string::npos
			|| value.size() < 5 || value.compare(value.size() - 4, 4, ".mdl") != 0) return false;
	return std::all_of(value.begin(), value.end(), [](unsigned char c) {
		return c >= 0x20 && c < 0x7f;
	});
}

bool ParseSlot(const nlohmann::json& value, ViewModelAddonSlotConfig& slot) {
	if(!value.is_object()
			|| !value.contains("addonId") || !value["addonId"].is_string()
			|| !value.contains("addonMdlSha256") || !value["addonMdlSha256"].is_string()
			|| !value.contains("parentBone") || !value["parentBone"].is_string()
			|| (value.contains("parentIndex") && !value["parentIndex"].is_number_integer())
			|| !value.contains("localPosition") || !value.contains("localAngles")) return false;
	slot.addonId = value["addonId"].get<std::string>();
	slot.addonMdlSha256 = value["addonMdlSha256"].get<std::string>();
	slot.parentBone = value["parentBone"].get<std::string>();
	const std::int64_t parentIndex = value.value("parentIndex", std::int64_t{-1});
	if(parentIndex < -1 || parentIndex >= ViewModelAddonConfig::MAX_PARENT_BONES)
		return false;
	slot.parentIndex = static_cast<int>(parentIndex);
	slot.scale = value.value("scale", 1.0f);
	slot.cameraBackwardDistance = value.value("cameraBackwardDistance", 0.0f);
	slot.enabled = value.value("enabled", true);
	const bool validParent = !slot.parentBone.empty()
		? IsValidBoneName(slot.parentBone)
		: slot.parentIndex >= 0
			&& slot.parentIndex < ViewModelAddonConfig::MAX_PARENT_BONES;
	const bool valid = IsValidAddonId(slot.addonId)
		&& ModelIdentity::IsSha256Value(slot.addonMdlSha256)
		&& validParent
		&& ReadVector(value["localPosition"], slot.localPosition)
		&& ReadVector(value["localAngles"], slot.localAngles)
		&& std::isfinite(slot.scale)
		&& slot.scale >= ViewModelAddonConfig::MIN_SCALE
		&& slot.scale <= ViewModelAddonConfig::MAX_SCALE
		&& std::isfinite(slot.cameraBackwardDistance)
		&& slot.cameraBackwardDistance
			>= ViewModelAddonConfig::MIN_CAMERA_BACKWARD_DISTANCE
		&& slot.cameraBackwardDistance
			<= ViewModelAddonConfig::MAX_CAMERA_BACKWARD_DISTANCE;
	if(valid) ViewModelAddonConfig::NormalizeSlotPrecision(slot);
	return valid;
}

bool ParseProfile(const nlohmann::json& value, ViewModelAddonProfile& profile) {
	if(!value.is_object()
			|| !value.contains("weaponId") || !value["weaponId"].is_number_integer()
			|| !value.contains("viewModelAssetId") || !value["viewModelAssetId"].is_string()
			|| !value.contains("sourceModel") || !value["sourceModel"].is_string()
			|| !value.contains("slots") || !value["slots"].is_array()) return false;
	profile.weaponId = value["weaponId"].get<int>();
	profile.viewModelAssetId = value["viewModelAssetId"].get<std::string>();
	profile.sourceModel = value["sourceModel"].get<std::string>();
	profile.rigSignature = value.value("rigSignature", std::string{});
	if(profile.weaponId < 0 || profile.weaponId > 255
			|| !ModelIdentity::IsSha256Value(profile.viewModelAssetId)
			|| !NormalizeModelPath(profile.sourceModel)
			|| (!profile.rigSignature.empty() && !ModelIdentity::IsSha256Value(profile.rigSignature))
			|| value["slots"].size() > ViewModelAddonConfig::MAX_SLOTS_PER_PROFILE) return false;
	for(const auto& item : value["slots"]) {
		ViewModelAddonSlotConfig slot;
		if(!ParseSlot(item, slot)) return false;
		profile.slots.push_back(std::move(slot));
	}
	return true;
}

nlohmann::json SerializeProfile(const ViewModelAddonProfile& profile) {
	nlohmann::json slots = nlohmann::json::array();
	for(const auto& slot : profile.slots) {
		ViewModelAddonSlotConfig normalized = slot;
		ViewModelAddonConfig::NormalizeSlotPrecision(normalized);
		nlohmann::json serialized = {
			{"addonId", normalized.addonId},
			{"addonMdlSha256", normalized.addonMdlSha256},
			{"parentBone", normalized.parentBone},
			{"parentIndex", normalized.parentIndex},
			{"localPosition", WriteVector(normalized.localPosition)},
			{"localAngles", WriteVector(normalized.localAngles)},
			{"scale", normalized.scale},
			{"enabled", normalized.enabled}
		};
		if(normalized.cameraBackwardDistance != 0.0f) {
			serialized["cameraBackwardDistance"] =
				normalized.cameraBackwardDistance;
		}
		slots.push_back(std::move(serialized));
	}
	nlohmann::json result = {
		{"weaponId", profile.weaponId},
		{"viewModelAssetId", profile.viewModelAssetId},
		{"sourceModel", profile.sourceModel},
		{"slots", std::move(slots)}
	};
	if(!profile.rigSignature.empty()) result["rigSignature"] = profile.rigSignature;
	return result;
}

} // namespace

float ViewModelAddonConfig::QuantizePositionComponent(float value) {
	return QuantizeDecimal(value, 1000000.0);
}

float ViewModelAddonConfig::QuantizeScale(float value) {
	return QuantizeDecimal(value, 10000.0);
}

float ViewModelAddonConfig::QuantizeCameraBackwardDistance(float value) {
	return QuantizeDecimal(value, 1000.0);
}

void ViewModelAddonConfig::NormalizeSlotPrecision(ViewModelAddonSlotConfig& slot) {
	slot.localPosition.x = QuantizePositionComponent(slot.localPosition.x);
	slot.localPosition.y = QuantizePositionComponent(slot.localPosition.y);
	slot.localPosition.z = QuantizePositionComponent(slot.localPosition.z);
	slot.scale = QuantizeScale(slot.scale);
	slot.cameraBackwardDistance = QuantizeCameraBackwardDistance(
		slot.cameraBackwardDistance);
}

std::string ViewModelAddonConfig::MakeKey(int weaponId, const std::string& viewModelAssetId) {
	return std::to_string(weaponId) + "\n" + viewModelAssetId;
}

void ViewModelAddonConfig::RebuildIndex() {
	m_index.clear();
	for(std::size_t index = 0; index < m_profiles.size(); ++index) {
		m_index.emplace(MakeKey(m_profiles[index].weaponId, m_profiles[index].viewModelAssetId), index);
	}
}

void ViewModelAddonConfig::Clear() {
	m_profiles.clear();
	m_index.clear();
	m_lastError.clear();
}

bool ViewModelAddonConfig::Load(std::optional<bool>* legacyRuntimeEnabled) {
	Clear();
	if(legacyRuntimeEnabled) legacyRuntimeEnabled->reset();
	try {
		if(!std::filesystem::exists(CONFIG_PATH)) return true;
		const auto size = std::filesystem::file_size(CONFIG_PATH);
		if(size == 0 || size > MAX_CONFIG_BYTES) {
			m_lastError = "configuration size is outside the supported range";
			return false;
		}
		std::ifstream stream(CONFIG_PATH, std::ios::binary);
		nlohmann::json document;
		stream >> document;
		if(!stream || !document.is_object() || document.value("schemaVersion", 0) != SCHEMA_VERSION
				|| !document.contains("profiles") || !document["profiles"].is_array()
				|| document["profiles"].size() > MAX_PROFILES) {
			m_lastError = "configuration schema is invalid or unsupported";
			return false;
		}
		// schema 2 historically stored the global feature switch beside profile
		// details. Report a valid legacy value to the startup migration only; it
		// is deliberately not retained by this details-only configuration object.
		if(legacyRuntimeEnabled && document.contains("runtimeEnabled")
				&& document["runtimeEnabled"].is_boolean()) {
			*legacyRuntimeEnabled = document["runtimeEnabled"].get<bool>();
		}
		std::set<std::string> keys;
		for(const auto& item : document["profiles"]) {
			ViewModelAddonProfile profile;
			if(!ParseProfile(item, profile)) {
				Clear();
				m_lastError = "configuration contains an invalid profile";
				return false;
			}
			const std::string key = MakeKey(profile.weaponId, profile.viewModelAssetId);
			if(!keys.insert(key).second) {
				Clear();
				m_lastError = "configuration contains a duplicate profile identity";
				return false;
			}
			m_profiles.push_back(std::move(profile));
		}
		RebuildIndex();
		if(G::Vars.viewModelAddonLog)
			spdlog::info("[ViewModelAddonConfig] Loaded {} stable profiles.", m_profiles.size());
		return true;
	} catch(const std::exception& error) {
		Clear();
		m_lastError = error.what();
		if(G::Vars.viewModelAddonLog)
			spdlog::warn("[ViewModelAddonConfig] Load failed: {}", m_lastError);
		return false;
	}
}

bool ViewModelAddonConfig::Save() const {
	m_lastError.clear();
	try {
		std::filesystem::create_directories(CONFIG_DIRECTORY);
		nlohmann::json profiles = nlohmann::json::array();
		for(const auto& profile : m_profiles) profiles.push_back(SerializeProfile(profile));
		const nlohmann::json document = {
			{"schemaVersion", SCHEMA_VERSION},
			{"profiles", std::move(profiles)}
		};
		{
			std::ofstream stream(TEMP_PATH, std::ios::binary | std::ios::trunc);
			if(!stream) throw std::runtime_error("could not create temporary configuration");
			stream << std::setw(2) << document;
			stream.flush();
			if(!stream) throw std::runtime_error("could not write temporary configuration completely");
		}
		const std::wstring temp = std::filesystem::path(TEMP_PATH).wstring();
		const std::wstring target = std::filesystem::path(CONFIG_PATH).wstring();
		if(!MoveFileExW(temp.c_str(), target.c_str(),
				MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
			throw std::runtime_error("atomic configuration replacement failed");
		}
		return true;
	} catch(const std::exception& error) {
		m_lastError = error.what();
		std::error_code ignored;
		std::filesystem::remove(TEMP_PATH, ignored);
		if(G::Vars.viewModelAddonLog)
			spdlog::warn("[ViewModelAddonConfig] Save failed: {}", m_lastError);
		return false;
	}
}

const ViewModelAddonProfile* ViewModelAddonConfig::Find(
		int weaponId, const std::string& viewModelAssetId) const {
	const auto found = m_index.find(MakeKey(weaponId, viewModelAssetId));
	return found == m_index.end() ? nullptr : &m_profiles[found->second];
}

ViewModelAddonProfile* ViewModelAddonConfig::FindMutable(
		int weaponId, const std::string& viewModelAssetId) {
	const auto found = m_index.find(MakeKey(weaponId, viewModelAssetId));
	return found == m_index.end() ? nullptr : &m_profiles[found->second];
}

bool ViewModelAddonConfig::Upsert(ViewModelAddonProfile profile) {
	ViewModelAddonProfile checked;
	if(!ParseProfile(SerializeProfile(profile), checked)) return false;
	const std::string key = MakeKey(checked.weaponId, checked.viewModelAssetId);
	const auto found = m_index.find(key);
	if(found == m_index.end()) {
		if(m_profiles.size() >= MAX_PROFILES) return false;
		m_profiles.push_back(std::move(checked));
	} else {
		m_profiles[found->second] = std::move(checked);
	}
	RebuildIndex();
	return true;
}

bool ViewModelAddonConfig::Remove(int weaponId, const std::string& viewModelAssetId) {
	const auto found = m_index.find(MakeKey(weaponId, viewModelAssetId));
	if(found == m_index.end()) return false;
	m_profiles.erase(m_profiles.begin() + static_cast<std::ptrdiff_t>(found->second));
	RebuildIndex();
	return true;
}

bool ViewModelAddonConfig::CommitProfile(ViewModelAddonProfile profile) {
	auto previous = m_profiles;
	if(!Upsert(std::move(profile))) {
		m_profiles = std::move(previous);
		RebuildIndex();
		m_lastError = "profile validation failed";
		return false;
	}
	if(!Save()) {
		m_profiles = std::move(previous);
		RebuildIndex();
		return false;
	}
	return true;
}

bool ViewModelAddonConfig::CommitProfileRemoval(
		int weaponId, const std::string& viewModelAssetId) {
	if(!Find(weaponId, viewModelAssetId)) return true;
	auto previous = m_profiles;
	if(!Remove(weaponId, viewModelAssetId)) {
		m_profiles = std::move(previous);
		RebuildIndex();
		m_lastError = "profile removal failed";
		return false;
	}
	if(!Save()) {
		m_profiles = std::move(previous);
		RebuildIndex();
		return false;
	}
	return true;
}
