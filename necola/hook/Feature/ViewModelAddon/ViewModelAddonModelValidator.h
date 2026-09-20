#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

enum class ViewModelAddonType : int {
	Static = 1,
	Jiggle = 2,
	Dynamic = 3,
	Scope = 4
};

inline bool IsSupportedViewModelAddonType(ViewModelAddonType type) {
	return type == ViewModelAddonType::Static
		|| type == ViewModelAddonType::Jiggle
		|| type == ViewModelAddonType::Dynamic
		|| type == ViewModelAddonType::Scope;
}

inline bool ViewModelAddonIsScope(ViewModelAddonType type) {
	return type == ViewModelAddonType::Scope;
}

inline bool ViewModelAddonSupportsScale(ViewModelAddonType type) {
	return type == ViewModelAddonType::Static
		|| type == ViewModelAddonType::Dynamic
		|| type == ViewModelAddonType::Scope;
}

inline bool ViewModelAddonAdvancesAnimation(ViewModelAddonType type) {
	return type == ViewModelAddonType::Jiggle
		|| type == ViewModelAddonType::Dynamic
		|| type == ViewModelAddonType::Scope;
}

struct ViewModelAddonModelValidation {
	bool valid = false;
	bool hasJiggleBone = false;
	int boneCount = 0;
	int sequenceCount = 0;
	int materialCount = 0;
	std::string error;
};

class ViewModelAddonModelValidator {
public:
	static constexpr std::size_t MAX_MDL_BYTES = 32u * 1024u * 1024u;
	static constexpr int MAX_STATIC_OR_JIGGLE_BONES = 16;
	static constexpr int MAX_DYNAMIC_BONES = 128;
	static constexpr int MAX_ADDON_MATERIALS = 16;
	static constexpr int MAX_ADDON_SEQUENCES = 64;

	ViewModelAddonModelValidation Validate(const std::vector<std::uint8_t>& mdlBytes,
		ViewModelAddonType declaredType) const;
};

namespace F { inline ViewModelAddonModelValidator ViewModelAddonValidator; }
