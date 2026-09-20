#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>


class WeaponSoundManager {
private:

	// WEAPON_ID -> List(SourceSoundName)
	using WeaponSoundMap = std::unordered_map<int, std::vector<std::string>>;

	// Max sounds per weapon slot for compact keying
	static constexpr int MAX_SOUNDS_PER_WEAPON = 32;

	// Max poly variants per weapon (kept in sync with AddonVPKLoader::MAX_VPK_PER_WEAPON)
	static constexpr int MAX_POLY_PER_WEAPON = 99;

	// Compact poly availability: key = weaponId * MAX_SOUNDS_PER_WEAPON + soundIndex,
	// value = set of fixed _nclN variants available in the game-root sound directory.
	using SoundPolyBits = std::unordered_map<int, std::unordered_set<int>>;
	using SoundCandidate = std::pair<int, std::string>;

public:
	WeaponSoundManager() {
		initSourceSoundName();
	}

	void addSourceSound(int weaponId, const std::string& soundName) {
		weaponSoundMap[weaponId].push_back(soundName);
	}

	bool hasSourceSound(int weaponId);
	const std::vector<std::string>& getSourceSounds(int weaponId);

	// Register that the fixed _nclN sample exists for a weapon/source/poly tuple.
	bool addSoundPoly(int weaponId, const std::string& sourceSoundName, int poly);
	int findSourceSoundIndex(int weaponId, const std::string& sourceSoundName);

	// Convert a source sound name to its _nclN variant
	// e.g., "weapons/pistol/gunfire/pistol_fire.wav" -> "weapons/pistol/gunfire/pistol_fire_ncl1.wav"
	static std::string convertToNecolaSoundName(const std::string& sourceSoundName, int poly);

	// Find matching source sound index for a weapon (-1 if not found)
	int findMatchingSourceSoundIndex(int weaponId, const char* pSample);

	// Find matching weapon id for sample across all configured source sounds (-1 if not found)
	int findMatchingWeaponId(const char* pSample);

	// Return the fixed _nclN sample when registered; otherwise the caller uses the original.
	std::string getPolySoundName(int weaponId, int soundIndex, int poly);

	void clear();

private:
	void initSourceSoundName();
	void rebuildMatchIndex();
	static std::string getTailMatchKey(const std::string& normalizedSample);
	static std::string getFileMatchKey(const std::string& normalizedSample);

	WeaponSoundMap weaponSoundMap;
	SoundPolyBits soundPolyBits;
	std::unordered_map<std::string, std::vector<SoundCandidate>> tailMatchIndex;
	std::unordered_map<std::string, std::vector<SoundCandidate>> fileMatchIndex;
};

namespace G { inline WeaponSoundManager WeaponSound; }
