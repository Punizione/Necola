#pragma once
#include "../../../sdk/SDK.h"
#include "WeaponKillCounter.h"


// Kill-count tracking mode constants
constexpr int KS_MODE_CHAPTER    = 1; // Per chapter: reset inGame at map_transition
constexpr int KS_MODE_GAME       = 2; // Per game session: backup/restore at map_transition / mission_lost
constexpr int KS_MODE_PERSISTENT = 3; // Persistent: base from file + inGame, saved on LevelInitPreEntity


class KillStatistics {
private:
	WeaponKillCounter weaponCounter;

	int getActiveMeleeSubtypeId();
	int getTrackedWeaponIdForKill(int iLocal, const char* weaponStr);
	bool isTrackedGun(int weaponId) const;
	bool isTrackedWeapon(int weaponId) const;
	void updateConvars();

public:
	int killCountMode = KS_MODE_GAME;

	void FireEventClient(const char* name, IGameEvent *event);
	void OnLevelInitPreEntity();
	void onLevelInitPreEntityWithDoc(nlohmann::json& doc);
	void LoadConfig();
	void SaveConfig();
	void loadFromDoc(const nlohmann::json& doc);
};

namespace F { inline KillStatistics KSCounter; }
