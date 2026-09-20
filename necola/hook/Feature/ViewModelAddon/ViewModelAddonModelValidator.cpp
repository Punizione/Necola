#include "ViewModelAddonModelValidator.h"
#include "../../../sdk/l4d2/entities/Studio.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <string_view>
#include <vector>

namespace {

constexpr std::uint32_t STUDIO_IDST = 0x54534449u;
constexpr std::int32_t STUDIO_PROC_NONE = 0;
constexpr std::int32_t STUDIO_LOOPING = 0x0001;
constexpr std::size_t STUDIO_HEADER_MIN_SIZE = 0xD4;
constexpr std::size_t SEQDESC_MIN_SIZE = 32;

template <typename T>
bool ReadValue(const std::vector<std::uint8_t>& bytes, std::size_t offset, T& value) {
	if(offset > bytes.size() || sizeof(T) > bytes.size() - offset) return false;
	std::memcpy(&value, bytes.data() + offset, sizeof(T));
	return true;
}

bool CheckedRange(std::size_t offset, std::size_t count, std::size_t stride,
		std::size_t limit) {
	if(offset > limit) return false;
	if(count != 0 && stride > (std::numeric_limits<std::size_t>::max)() / count) return false;
	const std::size_t bytes = count * stride;
	return bytes <= limit - offset;
}

bool ReadRelativeString(const std::vector<std::uint8_t>& bytes, std::size_t base,
		std::int32_t relativeOffset, std::size_t declaredLength, std::string_view& value) {
	if(relativeOffset <= 0) return false;
	const std::size_t relative = static_cast<std::size_t>(relativeOffset);
	if(relative > declaredLength || base > declaredLength - relative) return false;
	const std::size_t start = base + relative;
	if(start >= declaredLength || start >= bytes.size()) return false;
	const auto* begin = reinterpret_cast<const char*>(bytes.data() + start);
	const void* terminator = std::memchr(begin, '\0', declaredLength - start);
	if(!terminator) return false;
	const auto* end = static_cast<const char*>(terminator);
	value = std::string_view(begin, static_cast<std::size_t>(end - begin));
	return !value.empty();
}

bool EqualsAsciiCaseInsensitive(std::string_view lhs, std::string_view rhs) {
	if(lhs.size() != rhs.size()) return false;
	for(std::size_t i = 0; i < lhs.size(); ++i) {
		unsigned char a = static_cast<unsigned char>(lhs[i]);
		unsigned char b = static_cast<unsigned char>(rhs[i]);
		if(a >= 'A' && a <= 'Z') a = static_cast<unsigned char>(a - 'A' + 'a');
		if(b >= 'A' && b <= 'Z') b = static_cast<unsigned char>(b - 'A' + 'a');
		if(a != b) return false;
	}
	return true;
}

bool HasPrefix(std::string_view value, std::string_view prefix) {
	return value.size() >= prefix.size() && value.substr(0, prefix.size()) == prefix;
}

int FindSequenceStride(const std::vector<std::uint8_t>& bytes, std::size_t base,
		int sequenceCount, std::size_t declaredLength) {
	if(sequenceCount <= 1) return 0;
	std::int32_t basePtr = 0;
	if(!ReadValue(bytes, base, basePtr)) return 0;
	for(int stride = 64; stride <= 512; stride += 4) {
		const std::size_t candidateOffset = base + static_cast<std::size_t>(stride);
		std::int32_t candidate = 0;
		if(!ReadValue(bytes, candidateOffset, candidate)) break;
		if(candidate == basePtr - stride
				&& CheckedRange(base, static_cast<std::size_t>(sequenceCount),
					static_cast<std::size_t>(stride), declaredLength)) {
			return stride;
		}
	}
	return 0;
}

bool IsNearlyZero(float value) {
	return std::isfinite(value) && std::fabs(value) <= 0.0001f;
}

bool IsIdentityRootPose(const std::vector<std::uint8_t>& bytes, std::size_t boneOffset) {
	float pos[3] = {};
	float quat[4] = {};
	if(!ReadValue(bytes, boneOffset + offsetof(mstudiobone_t, pos), pos)
			|| !ReadValue(bytes, boneOffset + offsetof(mstudiobone_t, quat), quat)) {
		return false;
	}
	if(!IsNearlyZero(pos[0]) || !IsNearlyZero(pos[1]) || !IsNearlyZero(pos[2])) return false;
	if(!IsNearlyZero(quat[0]) || !IsNearlyZero(quat[1]) || !IsNearlyZero(quat[2])
			|| !std::isfinite(quat[3]) || std::fabs(std::fabs(quat[3]) - 1.0f) > 0.0001f) {
		return false;
	}
	return true;
}

ViewModelAddonModelValidation Failure(const std::string& reason) {
	ViewModelAddonModelValidation result;
	result.error = reason;
	return result;
}

bool IsSupportedL4D2StudioVersion(std::int32_t version) {
	// Current L4D2 assets in the supported game build use both 49 and 53.
	// Do not accept the unverified intermediate layouts merely because their
	// numeric value falls between those versions.
	return version == 49 || version == 53;
}

} // namespace

ViewModelAddonModelValidation ViewModelAddonModelValidator::Validate(
		const std::vector<std::uint8_t>& mdlBytes, ViewModelAddonType declaredType) const {
	if(!IsSupportedViewModelAddonType(declaredType)) {
		return Failure("unsupported addon type");
	}
	if(mdlBytes.size() < STUDIO_HEADER_MIN_SIZE || mdlBytes.size() > MAX_MDL_BYTES) {
		return Failure("MDL size is outside the supported range");
	}

	std::uint32_t id = 0;
	std::int32_t version = 0;
	std::int32_t declaredLengthValue = 0;
	if(!ReadValue(mdlBytes, 0x00, id) || !ReadValue(mdlBytes, 0x04, version)
			|| !ReadValue(mdlBytes, 0x4C, declaredLengthValue)) {
		return Failure("truncated MDL header");
	}
	if(id != STUDIO_IDST) return Failure("MDL signature is not IDST");
	if(!IsSupportedL4D2StudioVersion(version)) {
		return Failure("MDL version is not a supported L4D2 version (49 or 53)");
	}
	if(declaredLengthValue <= 0
			|| static_cast<std::size_t>(declaredLengthValue) != mdlBytes.size()) {
		return Failure("MDL declared length does not match the visible file");
	}
	const std::size_t declaredLength = static_cast<std::size_t>(declaredLengthValue);

	std::int32_t boneCount = 0;
	std::int32_t boneIndex = 0;
	std::int32_t hitboxSetCount = 0;
	std::int32_t hitboxSetIndex = 0;
	std::int32_t sequenceCount = 0;
	std::int32_t sequenceIndex = 0;
	std::int32_t materialCount = 0;
	if(!ReadValue(mdlBytes, 0x9C, boneCount) || !ReadValue(mdlBytes, 0xA0, boneIndex)
			|| !ReadValue(mdlBytes, 0xAC, hitboxSetCount)
			|| !ReadValue(mdlBytes, 0xB0, hitboxSetIndex)
			|| !ReadValue(mdlBytes, 0xBC, sequenceCount)
			|| !ReadValue(mdlBytes, 0xC0, sequenceIndex)
			|| !ReadValue(mdlBytes, 0xCC, materialCount)) {
		return Failure("truncated MDL structure counts");
	}
	const int maximumBoneCount = (declaredType == ViewModelAddonType::Dynamic
			|| ViewModelAddonIsScope(declaredType))
		? MAX_DYNAMIC_BONES : MAX_STATIC_OR_JIGGLE_BONES;
	if(boneCount <= 0 || boneCount > maximumBoneCount) {
		return Failure("addon must contain between 1 and "
			+ std::to_string(maximumBoneCount) + " bones for its declared type");
	}
	if(materialCount < 0 || materialCount > MAX_ADDON_MATERIALS) {
		return Failure("addon contains more than 16 materials");
	}
	if(sequenceCount <= 0 || sequenceCount > MAX_ADDON_SEQUENCES) {
		return Failure("addon must contain between 1 and 64 local sequences");
	}
	if(hitboxSetCount < 0 || hitboxSetIndex < 0
			|| !CheckedRange(static_cast<std::size_t>(hitboxSetIndex),
				static_cast<std::size_t>(hitboxSetCount), sizeof(mstudiohitboxset_t), declaredLength)) {
		return Failure("hitbox set table is outside the MDL");
	}
	for(int i = 0; i < hitboxSetCount; ++i) {
		const std::size_t setOffset = static_cast<std::size_t>(hitboxSetIndex)
			+ static_cast<std::size_t>(i) * sizeof(mstudiohitboxset_t);
		std::int32_t hitboxCount = 0;
		if(!ReadValue(mdlBytes, setOffset + offsetof(mstudiohitboxset_t, numhitboxes), hitboxCount)
				|| hitboxCount < 0) {
			return Failure("hitbox set contains an invalid hitbox count");
		}
		if(hitboxCount > 0) return Failure("addon must not contain hitboxes");
	}
	if(boneIndex < 0 || !CheckedRange(static_cast<std::size_t>(boneIndex),
			static_cast<std::size_t>(boneCount), sizeof(mstudiobone_t), declaredLength)) {
		return Failure("bone table is outside the MDL");
	}

	std::vector<int> parents(static_cast<std::size_t>(boneCount), -2);
	int rootIndex = -1;
	bool hasJiggle = false;
	bool hasAdsBone = false;
	for(int i = 0; i < boneCount; ++i) {
		const std::size_t boneOffset = static_cast<std::size_t>(boneIndex)
			+ static_cast<std::size_t>(i) * sizeof(mstudiobone_t);
		std::int32_t nameOffset = 0;
		std::int32_t parent = -2;
		std::int32_t procType = 0;
		std::int32_t procIndex = 0;
		if(!ReadValue(mdlBytes, boneOffset + offsetof(mstudiobone_t, sznameindex), nameOffset)
				|| !ReadValue(mdlBytes, boneOffset + offsetof(mstudiobone_t, parent), parent)
				|| !ReadValue(mdlBytes, boneOffset + offsetof(mstudiobone_t, proctype), procType)
				|| !ReadValue(mdlBytes, boneOffset + offsetof(mstudiobone_t, procindex), procIndex)) {
			return Failure("truncated bone record");
		}
		std::string_view boneName;
		if(!ReadRelativeString(mdlBytes, boneOffset, nameOffset, declaredLength, boneName)) {
			return Failure("bone name is invalid or unterminated");
		}
		if(parent < -1 || parent >= boneCount || parent == i) {
			return Failure("bone parent index is invalid");
		}
		parents[static_cast<std::size_t>(i)] = parent;
		if(parent == -1) {
			if(rootIndex != -1) return Failure("addon has more than one root bone");
			rootIndex = i;
			if(boneName != "ncl_addon_root") return Failure("root bone must be ncl_addon_root");
			if(!IsIdentityRootPose(mdlBytes, boneOffset)) {
				return Failure("ncl_addon_root bind pose must be identity at the model origin");
			}
		} else if(declaredType != ViewModelAddonType::Dynamic
				&& !ViewModelAddonIsScope(declaredType)
				&& !HasPrefix(boneName, "ncl_")) {
			return Failure("type 1/type 2 addon child bones must use the ncl_ prefix");
		}
		if(EqualsAsciiCaseInsensitive(boneName, "ncl_addon_ads")) hasAdsBone = true;

		if(procType == STUDIO_PROC_JIGGLE) {
			if(parent == -1) return Failure("ncl_addon_root must not be a jiggle bone");
			if(procIndex <= 0) return Failure("jiggle bone has no procedure data");
			const std::size_t procRelative = static_cast<std::size_t>(procIndex);
			if(procRelative > declaredLength || boneOffset > declaredLength - procRelative
					|| declaredLength - (boneOffset + procRelative) < sizeof(std::int32_t)) {
				return Failure("jiggle procedure data is outside the MDL");
			}
			hasJiggle = true;
		} else if(procType != STUDIO_PROC_NONE) {
			return Failure("addon uses an unsupported procedural bone type");
		}
	}
	if(rootIndex < 0) return Failure("addon has no root bone");

	for(int i = 0; i < boneCount; ++i) {
		int cursor = i;
		int steps = 0;
		while(cursor != -1 && cursor != rootIndex && steps <= boneCount) {
			cursor = parents[static_cast<std::size_t>(cursor)];
			++steps;
		}
		if(cursor != rootIndex || steps > boneCount) {
			return Failure("bone hierarchy is cyclic or not rooted at ncl_addon_root");
		}
	}

	if(sequenceIndex < 0 || !CheckedRange(static_cast<std::size_t>(sequenceIndex), 1,
			SEQDESC_MIN_SIZE, declaredLength)) {
		return Failure("local sequence table is outside the MDL");
	}
	const std::size_t sequenceBase = static_cast<std::size_t>(sequenceIndex);
	const int stride = FindSequenceStride(mdlBytes, sequenceBase, sequenceCount, declaredLength);
	if(sequenceCount > 1 && stride == 0) {
		return Failure("local sequence stride could not be validated");
	}

	bool foundIdle = false;
	bool foundIdleAds = false;
	for(int i = 0; i < sequenceCount; ++i) {
		const std::size_t entryOffset = sequenceBase
			+ static_cast<std::size_t>(i) * static_cast<std::size_t>(sequenceCount == 1 ? 0 : stride);
		std::int32_t labelOffset = 0;
		if(!ReadValue(mdlBytes, entryOffset + 0x04, labelOffset)) {
			return Failure("truncated local sequence record");
		}
		std::string_view label;
		if(!ReadRelativeString(mdlBytes, entryOffset, labelOffset, declaredLength, label)) continue;
		std::int32_t flags = 0;
		if(!ReadValue(mdlBytes, entryOffset + 0x0C, flags)) {
			return Failure("truncated local sequence record");
		}
		if((flags & STUDIO_LOOPING) == 0) continue;
		if(EqualsAsciiCaseInsensitive(label, "idle")) foundIdle = true;
		if(EqualsAsciiCaseInsensitive(label, "idle_ads")) foundIdleAds = true;
	}
	if(!foundIdle) return Failure("addon must contain a valid idle loop sequence");
	if(ViewModelAddonIsScope(declaredType) && !foundIdleAds)
		return Failure("type 4 addon must contain a valid idle_ads loop sequence");
	if(ViewModelAddonIsScope(declaredType) && !hasAdsBone)
		return Failure("type 4 addon must contain ncl_addon_ads");

	if(ViewModelAddonSupportsScale(declaredType) && hasJiggle) {
		return Failure(declaredType == ViewModelAddonType::Static
			? "type 1 addon contains a jiggle bone"
			: ViewModelAddonIsScope(declaredType)
				? "type 4 addon contains a jiggle bone"
				: "type 3 addon contains a jiggle bone");
	}
	if(declaredType == ViewModelAddonType::Jiggle && !hasJiggle) {
		return Failure("type 2 addon does not contain a jiggle bone");
	}

	ViewModelAddonModelValidation result;
	result.valid = true;
	result.hasJiggleBone = hasJiggle;
	result.boneCount = boneCount;
	result.sequenceCount = sequenceCount;
	result.materialCount = materialCount;
	return result;
}
