#pragma once

#include "../../../sdk/l4d2/entities/Studio.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>

namespace ViewModelAddonModelAccess {

inline const mstudiobone_t* GetUsableBoneRecord(const studiohdr_t* header,
		int boneIndex) {
	if(!header || header->length <= 0 || boneIndex < 0
			|| boneIndex >= header->numbones) return nullptr;

	const auto begin = reinterpret_cast<std::uintptr_t>(header);
	const auto length = static_cast<std::size_t>(header->length);
	if(length < STUDIOHDR_VERIFIED_PREFIX_SIZE
			|| begin > (std::numeric_limits<std::uintptr_t>::max)() - length
			|| header->boneindex < 0) return nullptr;
	const auto boneTableOffset = static_cast<std::size_t>(header->boneindex);
	if(static_cast<std::size_t>(boneIndex)
			> length / sizeof(mstudiobone_t)) return nullptr;
	const auto indexOffset = static_cast<std::size_t>(boneIndex) * sizeof(mstudiobone_t);
	if(boneTableOffset > length || indexOffset > length - boneTableOffset
			|| sizeof(mstudiobone_t) > length - boneTableOffset - indexOffset) return nullptr;
	return reinterpret_cast<const mstudiobone_t*>(begin + boneTableOffset + indexOffset);
}

// Some otherwise loadable workshop models deliberately redirect selected
// sznameindex fields to decoy payloads. Rendering remains index based, but an
// editor must not treat those bytes as a persistent parent-bone identity.
inline bool CopyUsableBoneName(const studiohdr_t* header, int boneIndex,
		std::string& output) {
	output.clear();
	const mstudiobone_t* bone = GetUsableBoneRecord(header, boneIndex);
	if(!bone) return false;
	const auto begin = reinterpret_cast<std::uintptr_t>(header);
	const auto length = static_cast<std::size_t>(header->length);
	const auto end = begin + length;
	const auto boneAddress = reinterpret_cast<std::uintptr_t>(bone);
	if(bone->sznameindex <= 0) return false;

	const auto relative = static_cast<std::size_t>(bone->sznameindex);
	if(relative >= static_cast<std::size_t>(end - boneAddress)) return false;
	const auto nameAddress = boneAddress + relative;
	const auto available = static_cast<std::size_t>(end - nameAddress);
	constexpr std::size_t MAX_EDITOR_BONE_NAME = 255;
	const auto limit = (std::min)(available, MAX_EDITOR_BONE_NAME + 1);
	const char* name = reinterpret_cast<const char*>(nameAddress);
	std::size_t size = 0;
	for(; size < limit && name[size] != '\0'; ++size) {
		const unsigned char character = static_cast<unsigned char>(name[size]);
		if(character < 0x20 || character > 0x7e) return false;
	}
	if(size == 0 || size >= limit || name[size] != '\0') return false;
	output.assign(name, size);
	return true;
}

} // namespace ViewModelAddonModelAccess
