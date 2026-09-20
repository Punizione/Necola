#include "./utils/WeaponSoundManager.h"
#include <algorithm>
#include <cctype>
#include <cstring>

namespace {
	std::string ToLowerCopy(std::string str) {
		std::transform(str.begin(), str.end(), str.begin(), [](unsigned char c) {
			return static_cast<char>(std::tolower(c));
		});
		return str;
	}

	std::string NormalizeSamplePath(const char* pSample) {
		if (!pSample || !pSample[0]) return "";
		const char* sample = pSample;
		if (*sample == ')') sample++;
		std::string normalized = ToLowerCopy(std::string(sample));
		std::replace(normalized.begin(), normalized.end(), '\\', '/');
		return normalized;
	}

	std::string NormalizeSamplePath(const std::string& sample) {
		return NormalizeSamplePath(sample.c_str());
	}
}

bool WeaponSoundManager::hasSourceSound(int weaponId) {
	return weaponSoundMap.find(weaponId) != weaponSoundMap.end();
}

const std::vector<std::string>& WeaponSoundManager::getSourceSounds(int weaponId) {
	return weaponSoundMap.at(weaponId);
}

int WeaponSoundManager::findSourceSoundIndex(int weaponId, const std::string& sourceSoundName) {
	auto it = weaponSoundMap.find(weaponId);
	if (it == weaponSoundMap.end()) return -1;
	const std::string normalizedSource = NormalizeSamplePath(sourceSoundName);
	const auto& sounds = it->second;
	for (int i = 0; i < static_cast<int>(sounds.size()); i++) {
		if (NormalizeSamplePath(sounds[i]) == normalizedSource) return i;
	}
	return -1;
}

bool WeaponSoundManager::addSoundPoly(int weaponId, const std::string& sourceSoundName, int poly) {
	const int idx = findSourceSoundIndex(weaponId, sourceSoundName);
	if (idx < 0 || idx >= MAX_SOUNDS_PER_WEAPON || poly <= 0 || poly > MAX_POLY_PER_WEAPON) {
		return false;
	}
	soundPolyBits[weaponId * MAX_SOUNDS_PER_WEAPON + idx].insert(poly);
	return true;
}

std::string WeaponSoundManager::convertToNecolaSoundName(const std::string& sourceSoundName, int poly) {
	if (poly == 0) {
		return sourceSoundName;
	}

	// Find the last '.' to locate the file extension
	size_t dotPos = sourceSoundName.rfind('.');
	if (dotPos == std::string::npos) {
		return sourceSoundName;
	}

	// Insert _nclN before the extension
	// e.g., "weapon_fire.wav" -> "weapon_fire_ncl1.wav"
	std::string result = sourceSoundName.substr(0, dotPos);
	result += "_ncl";
	result += std::to_string(poly);
	result += sourceSoundName.substr(dotPos);
	return result;
}

int WeaponSoundManager::findMatchingSourceSoundIndex(int weaponId, const char* pSample) {
	if (!hasSourceSound(weaponId)) return -1;
	const std::string sample = NormalizeSamplePath(pSample);
	if (sample.empty()) return -1;

	const auto& sounds = getSourceSounds(weaponId);
	for (int i = 0; i < static_cast<int>(sounds.size()); i++) {
		std::string source = ToLowerCopy(sounds[i]);
		if (sample.find(source) != std::string::npos) {
			return i;
		}
	}
	return -1;
}

int WeaponSoundManager::findMatchingWeaponId(const char* pSample) {
	const std::string sample = NormalizeSamplePath(pSample);
	if (sample.empty()) return -1;

	const std::string tailKey = getTailMatchKey(sample);
	if (!tailKey.empty()) {
		auto it = tailMatchIndex.find(tailKey);
		if (it != tailMatchIndex.end()) {
			for (const auto& [weaponId, source] : it->second) {
				if (sample.find(source) != std::string::npos) {
					return weaponId;
				}
			}
		}
	}

	const std::string fileKey = getFileMatchKey(sample);
	if (!fileKey.empty()) {
		auto it = fileMatchIndex.find(fileKey);
		if (it != fileMatchIndex.end()) {
			for (const auto& [weaponId, source] : it->second) {
				if (sample.find(source) != std::string::npos) {
					return weaponId;
				}
			}
		}
	}

	for (const auto& [weaponId, sounds] : weaponSoundMap) {
		for (const auto& sourceSound : sounds) {
			std::string source = ToLowerCopy(sourceSound);
			if (sample.find(source) != std::string::npos) {
				return weaponId;
			}
		}
	}
	return -1;
}

std::string WeaponSoundManager::getPolySoundName(int weaponId, int soundIndex, int poly) {
	if (poly <= 0 || poly > MAX_POLY_PER_WEAPON || soundIndex < 0 || soundIndex >= MAX_SOUNDS_PER_WEAPON) return "";
	const int key = weaponId * MAX_SOUNDS_PER_WEAPON + soundIndex;
	auto soundIt = soundPolyBits.find(key);
	if (soundIt != soundPolyBits.end() && soundIt->second.find(poly) != soundIt->second.end()) {
		auto weaponIt = weaponSoundMap.find(weaponId);
		if (weaponIt != weaponSoundMap.end() && soundIndex < static_cast<int>(weaponIt->second.size())) {
			return convertToNecolaSoundName(weaponIt->second[soundIndex], poly);
		}
	}
	// No variant for this poly, caller should use original sound
	return "";
}

void WeaponSoundManager::clear() {
	soundPolyBits.clear();
}

std::string WeaponSoundManager::getTailMatchKey(const std::string& normalizedSample) {
	size_t lastSlash = normalizedSample.rfind('/');
	if (lastSlash == std::string::npos || lastSlash == 0) return "";
	size_t secondLastSlash = normalizedSample.rfind('/', lastSlash - 1);
	if (secondLastSlash == std::string::npos) return "";
	return normalizedSample.substr(secondLastSlash + 1);
}

std::string WeaponSoundManager::getFileMatchKey(const std::string& normalizedSample) {
	size_t lastSlash = normalizedSample.rfind('/');
	if (lastSlash == std::string::npos || lastSlash + 1 >= normalizedSample.size()) return "";
	return normalizedSample.substr(lastSlash + 1);
}

void WeaponSoundManager::rebuildMatchIndex() {
	tailMatchIndex.clear();
	fileMatchIndex.clear();

	for (const auto& [weaponId, sounds] : weaponSoundMap) {
		for (const auto& sourceSound : sounds) {
			std::string source = ToLowerCopy(sourceSound);

			const std::string tailKey = getTailMatchKey(source);
			if (!tailKey.empty()) {
				tailMatchIndex[tailKey].emplace_back(weaponId, source);
			}

			const std::string fileKey = getFileMatchKey(source);
			if (!fileKey.empty()) {
				fileMatchIndex[fileKey].emplace_back(weaponId, source);
			}
		}
	}
}

void WeaponSoundManager::initSourceSoundName() {
	//pistol
	addSourceSound(1, "weapons/pistol/gunfire/pistol_fire.wav");
	
	addSourceSound(1, "weapons/pistol/gunother/pistol_clip_in_1.wav");
	addSourceSound(1, "weapons/pistol/gunother/pistol_clip_locked_1.wav");
	addSourceSound(1, "weapons/pistol/gunother/pistol_clip_out_1.wav");
	addSourceSound(1, "weapons/pistol/gunother/pistol_deploy_1.wav");
	addSourceSound(1, "weapons/pistol/gunother/pistol_slideback_1.wav");
	addSourceSound(1, "weapons/pistol/gunother/pistol_slideforward_1.wav");
	addSourceSound(1, "weapons/pistol_silver/gunother/pistol_silver_deploy_1.wav");
	addSourceSound(1, "weapons/pistol_silver/gunfire/pistol_fire.wav");

	addSourceSound(1, "weapons/pistol/gunfire/pistol_dual_fire.wav");

	addSourceSound(1, "weapons/dual_pistol/gunother/dualpistol_clip_in_1.wav");
	addSourceSound(1, "weapons/dual_pistol/gunother/dualpistol_clip_out_1.wav");
	addSourceSound(1, "weapons/dual_pistol/gunother/dualpistol_deploy_1.wav");

	//uzi
	addSourceSound(2, "weapons/smg/gunfire/smg_fire_1.wav");
	addSourceSound(2, "weapons/smg/gunfire/smg_fire_1_incendiary.wav");

	addSourceSound(2, "weapons/smg/gunother/smg_clip_in_1.wav");
	addSourceSound(2, "weapons/smg/gunother/smg_clip_locked_1.wav");
	addSourceSound(2, "weapons/smg/gunother/smg_clip_out_1.wav");
	addSourceSound(2, "weapons/smg/gunother/smg_deploy_1.wav");
	addSourceSound(2, "weapons/smg/gunother/smg_slideback_1.wav");
	addSourceSound(2, "weapons/smg/gunother/smg_slideforward_1.wav");

	//pumpshotgun
	addSourceSound(3, "weapons/shotgun/gunfire/shotgun_fire_1.wav");
	addSourceSound(3, "weapons/shotgun/gunfire/shotgun_fire_1_incendiary.wav");

	addSourceSound(3, "weapons/shotgun/gunother/shotgun_deploy_1.wav");
	addSourceSound(3, "weapons/shotgun/gunother/shotgun_load_shell_2.wav");
	addSourceSound(3, "weapons/shotgun/gunother/shotgun_load_shell_4.wav");
	addSourceSound(3, "weapons/shotgun/gunother/shotgun_pump_1.wav");


	//autoshotgun
	addSourceSound(4, "weapons/auto_shotgun/gunfire/auto_shotgun_fire_1.wav");
	addSourceSound(4, "weapons/auto_shotgun/gunfire/auto_shotgun_fire_1_incendiary.wav");

	addSourceSound(4, "weapons/auto_shotgun/gunother/auto_shotgun_load_shell_2.wav");
	addSourceSound(4, "weapons/auto_shotgun/gunother/auto_shotgun_load_shell_4.wav");
	addSourceSound(4, "weapons/auto_shotgun/gunother/autoshotgun_boltback.wav");
	addSourceSound(4, "weapons/auto_shotgun/gunother/autoshotgun_boltforward.wav");
	addSourceSound(4, "weapons/auto_shotgun/gunother/autoshotgun_deploy_1.wav");

	//m16
	addSourceSound(5, "weapons/rifle/gunfire/rifle_fire_1.wav");
	addSourceSound(5, "weapons/rifle/gunfire/rifle_fire_1_incendiary.wav");

	addSourceSound(5, "weapons/rifle/gunother/rifle_fullautobutton_1.wav");
	addSourceSound(5, "weapons/rifle/gunother/rifle_ready_1.wav");
	addSourceSound(5, "weapons/rifle/gunother/rifle_slideback_1.wav");
	addSourceSound(5, "weapons/rifle/gunother/rifle_slideforward_1.wav");
	addSourceSound(5, "weapons/rifle/gunother/rifle_clip_in_1.wav");
	addSourceSound(5, "weapons/rifle/gunother/rifle_clip_locked_1.wav");
	addSourceSound(5, "weapons/rifle/gunother/rifle_clip_out_1.wav");
	addSourceSound(5, "weapons/rifle/gunother/rifle_deploy_1.wav");

	//hunting rifle
	addSourceSound(6, "weapons/hunting_rifle/gunfire/hunting_rifle_fire_1.wav");
	addSourceSound(6, "weapons/hunting_rifle/gunfire/hunting_rifle_fire_1_incendiary.wav");

	addSourceSound(6, "weapons/hunting_rifle/gunother/hunting_rifle_boltback.wav");
	addSourceSound(6, "weapons/hunting_rifle/gunother/hunting_rifle_boltforward.wav");
	addSourceSound(6, "weapons/hunting_rifle/gunother/hunting_rifle_clipin.wav");
	addSourceSound(6, "weapons/hunting_rifle/gunother/hunting_rifle_cliplocked.wav");
	addSourceSound(6, "weapons/hunting_rifle/gunother/hunting_rifle_clipout.wav");
	addSourceSound(6, "weapons/hunting_rifle/gunother/hunting_rifle_deploy_1.wav");
	addSourceSound(6, "weapons/hunting_rifle/gunother/hunting_rifle_push_button_1.wav");
	addSourceSound(6, "weapons/hunting_rifle/gunother/hunting_rifle_zoom.wav");

	//mac10
	addSourceSound(7, "weapons/smg_silenced/gunfire/smg_fire_1.wav");
	addSourceSound(7, "weapons/smg_silenced/gunfire/smg_fire_1_incendiary.wav");

	addSourceSound(7, "weapons/smg_silenced/gunother/smg_clip_in_1.wav");
	addSourceSound(7, "weapons/smg_silenced/gunother/smg_clip_locked_1.wav");
	addSourceSound(7, "weapons/smg_silenced/gunother/smg_clip_out_1.wav");
	addSourceSound(7, "weapons/smg_silenced/gunother/smg_silenced_deploy_1.wav");
	addSourceSound(7, "weapons/smg_silenced/gunother/smg_fullautobutton_1.wav");
	addSourceSound(7, "weapons/smg_silenced/gunother/smg_slideback_1.wav");
	addSourceSound(7, "weapons/smg_silenced/gunother/smg_slideforward_1.wav");


	//chrome shotgun
	addSourceSound(8, "weapons/shotgun_chrome/gunfire/shotgun_fire_1.wav");
	addSourceSound(8, "weapons/shotgun_chrome/gunfire/shotgun_fire_1_incendiary.wav");

	addSourceSound(8, "weapons/shotgun_chrome/gunother/shotgun_deploy_1.wav");
	addSourceSound(8, "weapons/shotgun_chrome/gunother/shotgun_load_shell_2.wav");
	addSourceSound(8, "weapons/shotgun_chrome/gunother/shotgun_load_shell_4.wav");
	addSourceSound(8, "weapons/shotgun_chrome/gunother/shotgun_pump_1.wav");


	//scar
	addSourceSound(9, "weapons/rifle_desert/gunfire/rifle_fire_1.wav");
	addSourceSound(9, "weapons/rifle_desert/gunfire/rifle_fire_1_incendiary.wav");

	addSourceSound(9, "weapons/rifle_desert/gunother/rifle_clip_in_1.wav");
	addSourceSound(9, "weapons/rifle_desert/gunother/rifle_clip_locked_1.wav");
	addSourceSound(9, "weapons/rifle_desert/gunother/rifle_clip_out_1.wav");
	addSourceSound(9, "weapons/rifle_desert/gunother/rifle_deploy_1.wav");
	addSourceSound(9, "weapons/rifle_desert/gunother/rifle_fullautobutton_1.wav");
	addSourceSound(9, "weapons/rifle_desert/gunother/rifle_ready_1.wav");
	addSourceSound(9, "weapons/rifle_desert/gunother/rifle_slideback_1.wav");
	addSourceSound(9, "weapons/rifle_desert/gunother/rifle_slideforward_1.wav");

	//military sniper
	addSourceSound(10, "weapons/sniper_military/gunfire/sniper_military_fire_1.wav");
	addSourceSound(10, "weapons/sniper_military/gunfire/sniper_military_fire_1_incendiary.wav");

	addSourceSound(10, "weapons/sniper_military/gunother/sniper_military_slideback_1.wav");
	addSourceSound(10, "weapons/sniper_military/gunother/sniper_military_slideforward_1.wav");
	addSourceSound(10, "weapons/sniper_military/gunother/sniper_military_clip_in_1.wav");
	addSourceSound(10, "weapons/sniper_military/gunother/sniper_military_clip_locked_1.wav");
	addSourceSound(10, "weapons/sniper_military/gunother/sniper_military_clip_out_1.wav");
	addSourceSound(10, "weapons/sniper_military/gunother/sniper_military_deploy_1.wav");
	addSourceSound(10, "weapons/sniper_military/gunother/sniper_military_push_button_1.wav");
	addSourceSound(10, "weapons/sniper_military/gunother/sniper_military_zoom.wav");

	//spas
	addSourceSound(11, "weapons/auto_shotgun_spas/gunfire/shotgun_fire_1.wav");
	addSourceSound(11, "weapons/auto_shotgun_spas/gunfire/shotgun_fire_1_incendiary.wav");

	addSourceSound(11, "weapons/auto_shotgun_spas/gunother/autoshotgun_deploy_1.wav");
	addSourceSound(11, "weapons/auto_shotgun_spas/gunother/autoshotgun_boltback.wav");
	addSourceSound(11, "weapons/auto_shotgun_spas/gunother/autoshotgun_boltforward.wav");
	addSourceSound(11, "weapons/auto_shotgun_spas/gunother/auto_shotgun_load_shell_2.wav");
	addSourceSound(11, "weapons/auto_shotgun_spas/gunother/auto_shotgun_load_shell_4.wav");
	addSourceSound(11, "weapons/auto_shotgun_spas/gunother/autoshotgun_pump_1.wav");

	//ak47
	addSourceSound(26, "weapons/rifle_ak47/gunfire/rifle_fire_1.wav");
	addSourceSound(26, "weapons/rifle_ak47/gunfire/rifle_fire_1_incendiary.wav");

	addSourceSound(26, "weapons/rifle_ak47/gunother/rifle_clip_in_1.wav");
	addSourceSound(26, "weapons/rifle_ak47/gunother/rifle_clip_locked_1.wav");
	addSourceSound(26, "weapons/rifle_ak47/gunother/rifle_clip_out_1.wav");
	addSourceSound(26, "weapons/rifle_ak47/gunother/rifle_deploy_1.wav");
	addSourceSound(26, "weapons/rifle_ak47/gunother/rifle_slideback.wav");
	addSourceSound(26, "weapons/rifle_ak47/gunother/rifle_slideforward.wav");

	//magnum
	addSourceSound(32, "weapons/magnum/gunfire/magnum_shoot.wav");

	addSourceSound(32, "weapons/magnum/gunother/pistol_clip_in_1.wav");
	addSourceSound(32, "weapons/magnum/gunother/pistol_clip_locked_1.wav");
	addSourceSound(32, "weapons/magnum/gunother/pistol_clip_out_1.wav");
	addSourceSound(32, "weapons/magnum/gunother/pistol_deploy_1.wav");
	addSourceSound(32, "weapons/magnum/gunother/pistol_slideback_1.wav");
	addSourceSound(32, "weapons/magnum/gunother/pistol_slideforward_1.wav");

	//mp5
	addSourceSound(33, "weapons/mp5navy/gunfire/mp5-1.wav");
	addSourceSound(33, "weapons/mp5navy/gunfire/mp5-1_incendiary.wav");

	addSourceSound(33, "weapons/mp5navy/gunother/mp5_clipin.wav");
	addSourceSound(33, "weapons/mp5navy/gunother/mp5_clipout.wav");
	addSourceSound(33, "weapons/mp5navy/gunother/mp5_deploy.wav");
	addSourceSound(33, "weapons/mp5navy/gunother/mp5_slideback.wav");

	//sg552
	addSourceSound(34, "weapons/sg552/gunfire/sg552-1.wav");
	addSourceSound(34, "weapons/sg552/gunfire/sg552-1_incendiary.wav");

	addSourceSound(34, "weapons/sg552/gunother/sg552_boltpull.wav");
	addSourceSound(34, "weapons/sg552/gunother/sg552_boltpullforward.wav");
	addSourceSound(34, "weapons/sg552/gunother/sg552_clipin.wav");
	addSourceSound(34, "weapons/sg552/gunother/sg552_clipout.wav");
	addSourceSound(34, "weapons/sg552/gunother/sg552_deploy.wav");

	//awp
	addSourceSound(35, "weapons/awp/gunfire/awp1.wav");
	addSourceSound(35, "weapons/awp/gunfire/awp1_incendiary.wav");

	addSourceSound(35, "weapons/awp/gunother/awp_bolt.wav");
	addSourceSound(35, "weapons/awp/gunother/awp_bolt_forward.wav");
	addSourceSound(35, "weapons/awp/gunother/awp_clipin.wav");
	addSourceSound(35, "weapons/awp/gunother/awp_clipout.wav");
	addSourceSound(35, "weapons/awp/gunother/awp_deploy.wav");

	//scout
	addSourceSound(36, "weapons/scout/gunfire/scout_fire-1.wav");
	addSourceSound(36, "weapons/scout/gunfire/scout_fire-1_incendiary.wav");

	addSourceSound(36, "weapons/scout/gunother/scout_bolt.wav");
	addSourceSound(36, "weapons/scout/gunother/scout_bolt_forward.wav");
	addSourceSound(36, "weapons/scout/gunother/scout_clipin.wav");
	addSourceSound(36, "weapons/scout/gunother/scout_clipin_locked.wav");
	addSourceSound(36, "weapons/scout/gunother/scout_clipout.wav");
	addSourceSound(36, "weapons/scout/gunother/scout_deploy.wav");

	//m60
	addSourceSound(37, "weapons/machinegun_m60/gunfire/machinegun_fire_1.wav");
	addSourceSound(37, "weapons/machinegun_m60/gunfire/machinegun_fire_1_incendiary.wav");

	addSourceSound(37, "weapons/machinegun_m60/gunother/rifle_clip_in_1.wav");
	addSourceSound(37, "weapons/machinegun_m60/gunother/rifle_clip_locked_1.wav");
	addSourceSound(37, "weapons/machinegun_m60/gunother/rifle_clip_out_1.wav");
	addSourceSound(37, "weapons/machinegun_m60/gunother/rifle_deploy_1.wav");
	addSourceSound(37, "weapons/machinegun_m60/gunother/rifle_slideback.wav");
	addSourceSound(37, "weapons/machinegun_m60/gunother/rifle_slideforward.wav");

	//grenade launcher
	addSourceSound(21, "weapons/grenade_launcher/grenadefire/grenade_launcher_fire_1.wav");
	addSourceSound(21, "weapons/grenade_launcher/grenadefire/grenade_launcher_explode_2.wav");

	addSourceSound(21, "weapons/grenade_launcher/grenadeother/grenade_launcher_actionclosed.wav");
	addSourceSound(21, "weapons/grenade_launcher/grenadeother/grenade_launcher_deploy_1.wav");
	addSourceSound(21, "weapons/grenade_launcher/grenadeother/grenade_launcher_latchopen.wav");
	addSourceSound(21, "weapons/grenade_launcher/grenadeother/grenade_launcher_shellin.wav");
	addSourceSound(21, "weapons/grenade_launcher/grenadeother/grenade_launcher_shellout.wav");


	//adrenaline
	addSourceSound(23, "weapons/adrenaline/adrenaline_cap_off.wav");
	addSourceSound(23, "weapons/adrenaline/adrenaline_needle_in.wav");
	addSourceSound(23, "weapons/adrenaline/adrenaline_needle_open.wav");

	//defibrillator
	addSourceSound(24, "weapons/defibrillator/defibrillator_deploy_1.wav");
	// addSourceSound(24, "weapons/defibrillator/defibrillator_use.wav");
	// addSourceSound(24, "weapons/defibrillator/defibrillator_use_start.wav");

	//molotov
	addSourceSound(13, "weapons/molotov/fire_idle_loop_1.wav");
	addSourceSound(13, "weapons/molotov/fire_ignite_2.wav");
	addSourceSound(13, "weapons/molotov/fire_loop_1.wav");

	//pills
	addSourceSound(15, "player/items/pain_pills/pills_deploy_1.wav");
	addSourceSound(15, "player/items/pain_pills/pills_deploy_2.wav");
	addSourceSound(15, "player/items/pain_pills/pills_deploy_3.wav");
	// addSourceSound(15, "player/items/pain_pills/pills_use_1.wav");

	

	//chainsaw
	addSourceSound(20, "weapons/chainsaw/chainsaw_die_01.wav");
	addSourceSound(20, "weapons/chainsaw/chainsaw_high_speed_lp_01.wav");
	addSourceSound(20, "weapons/chainsaw/chainsaw_idle_lp_01.wav");
	addSourceSound(20, "weapons/chainsaw/chainsaw_start_01.wav");
	addSourceSound(20, "weapons/chainsaw/chainsaw_start_02.wav");

	//bat
	addSourceSound(60, "weapons/bat/bat_deploy_1.wav");
	addSourceSound(60, "weapons/bat/melee_cricket_bat_01.wav");
	addSourceSound(60, "weapons/bat/melee_cricket_bat_02.wav");
	addSourceSound(60, "weapons/bat/melee_cricket_bat_03.wav");
	addSourceSound(60, "weapons/bat/bat_impact_world1.wav");
	addSourceSound(60, "weapons/bat/bat_impact_world2.wav");
	addSourceSound(60, "weapons/bat/bat_swing_miss1.wav");
	addSourceSound(60, "weapons/bat/bat_swing_miss2.wav");

	

	//cricketbat
	addSourceSound(61, "weapons/cricketbat/cricket_bat_deploy_1.wav");
	addSourceSound(61, "weapons/cricketbat/melee_cricket_bat_01.wav");
	addSourceSound(61, "weapons/cricketbat/melee_cricket_bat_02.wav");
	addSourceSound(61, "weapons/cricketbat/melee_cricket_bat_03.wav");
	addSourceSound(61, "weapons/cricketbat/bat_impact_world1.wav");
	addSourceSound(61, "weapons/cricketbat/bat_impact_world2.wav");
	addSourceSound(61, "weapons/cricketbat/bat_swing_miss1.wav");
	addSourceSound(61, "weapons/cricketbat/bat_swing_miss2.wav");

	//crowbar
	addSourceSound(62, "weapons/crowbar/crowbar_deploy_1.wav");
	addSourceSound(62, "weapons/crowbar/crowbar_impact_flesh1.wav");
	addSourceSound(62, "weapons/crowbar/crowbar_impact_flesh2.wav");
	addSourceSound(62, "weapons/crowbar/crowbar_impact_world1.wav");
	addSourceSound(62, "weapons/crowbar/crowbar_impact_world2.wav");
	addSourceSound(62, "weapons/crowbar/crowbar_swing_miss1.wav");
	addSourceSound(62, "weapons/crowbar/crowbar_swing_miss2.wav");

	//guitar
	addSourceSound(63, "weapons/guitar/guitar_deploy_1.wav");
	addSourceSound(63, "weapons/guitar/melee_guitar_01.wav");
	addSourceSound(63, "weapons/guitar/melee_guitar_02.wav");
	addSourceSound(63, "weapons/guitar/melee_guitar_03.wav");
	addSourceSound(63, "weapons/guitar/melee_guitar_04.wav");
	addSourceSound(63, "weapons/guitar/melee_guitar_05.wav");
	addSourceSound(63, "weapons/guitar/melee_guitar_07.wav");
	addSourceSound(63, "weapons/guitar/melee_guitar_08.wav");
	addSourceSound(63, "weapons/guitar/melee_guitar_10.wav");
	addSourceSound(63, "weapons/guitar/melee_guitar_11.wav");
	addSourceSound(63, "weapons/guitar/melee_guitar_12.wav");
	addSourceSound(63, "weapons/guitar/melee_guitar_13.wav");
	addSourceSound(63, "weapons/guitar/melee_guitar_14.wav");
	addSourceSound(63, "weapons/guitar/guitar_hit_world_01.wav");
	addSourceSound(63, "weapons/guitar/guitar_hit_world_02.wav");
	addSourceSound(63, "weapons/guitar/guitar_hit_world_03.wav");
	addSourceSound(63, "weapons/guitar/guitar_hit_world_04.wav");
	addSourceSound(63, "weapons/guitar/guitar_hit_world_05.wav");
	addSourceSound(63, "weapons/guitar/guitar_swing_miss1.wav");
	addSourceSound(63, "weapons/guitar/guitar_swing_miss2.wav");

	//axe
	addSourceSound(64, "weapons/axe/axe_break.wav");
	addSourceSound(64, "weapons/axe/axe_deploy_1.wav");
	addSourceSound(64, "weapons/axe/axe_impact_flesh1.wav");
	addSourceSound(64, "weapons/axe/axe_impact_flesh2.wav");
	addSourceSound(64, "weapons/axe/axe_impact_flesh3.wav");
	addSourceSound(64, "weapons/axe/melee_axe_01.wav");
	addSourceSound(64, "weapons/axe/melee_axe_02.wav");
	addSourceSound(64, "weapons/axe/melee_axe_03.wav");
	addSourceSound(64, "weapons/axe/axe_impact_world1.wav");
	addSourceSound(64, "weapons/axe/axe_impact_world2.wav");
	addSourceSound(64, "weapons/axe/axe_swing_miss1.wav");
	addSourceSound(64, "weapons/axe/axe_swing_miss2.wav");

	//pan
	addSourceSound(65, "weapons/pan/pan_deploy_1.wav");
	addSourceSound(65, "weapons/pan/melee_frying_pan_01.wav");
	addSourceSound(65, "weapons/pan/melee_frying_pan_02.wav");
	addSourceSound(65, "weapons/pan/melee_frying_pan_03.wav");
	addSourceSound(65, "weapons/pan/melee_frying_pan_04.wav");
	addSourceSound(65, "weapons/pan/pan_impact_world1.wav");
	addSourceSound(65, "weapons/pan/pan_impact_world2.wav");
	addSourceSound(65, "weapons/pan/pan_impact_world3.wav");
	addSourceSound(65, "weapons/pan/pan_swing_miss1.wav");
	addSourceSound(65, "weapons/pan/pan_swing_miss2.wav");

	//golfglub
	addSourceSound(66, "weapons/golf_club/golf_club_deploy_1.wav");
	addSourceSound(66, "weapons/golf_club/wpn_golf_club_melee_01.wav");
	addSourceSound(66, "weapons/golf_club/wpn_golf_club_melee_02.wav");
	addSourceSound(66, "weapons/golf_club/wpn_golf_club_impact_world1.wav");
	addSourceSound(66, "weapons/golf_club/wpn_golf_club_impact_world2.wav");
	addSourceSound(66, "weapons/golf_club/wpn_golf_club_swing_miss1.wav");
	addSourceSound(66, "weapons/golf_club/wpn_golf_club_swing_miss2.wav");

	

	//katana
	addSourceSound(67, "weapons/katana/katana_deploy_1.wav");
	addSourceSound(67, "weapons/katana/melee_katana_01.wav");
	addSourceSound(67, "weapons/katana/melee_katana_02.wav");
	addSourceSound(67, "weapons/katana/melee_katana_03.wav");
	addSourceSound(67, "weapons/katana/katana_impact_world1.wav");
	addSourceSound(67, "weapons/katana/katana_impact_world2.wav");
	addSourceSound(67, "weapons/katana/katana_swing_miss1.wav");
	addSourceSound(67, "weapons/katana/katana_swing_miss2.wav");

	//knife
	addSourceSound(68, "weapons/knife/knife_hitwall1.wav");
	addSourceSound(68, "weapons/knife/melee_knife_01.wav");
	addSourceSound(68, "weapons/knife/melee_knife_02.wav");
	addSourceSound(68, "weapons/knife/knife_impact_world1.wav");
	addSourceSound(68, "weapons/knife/knife_impact_world2.wav");
	addSourceSound(68, "weapons/knife/knife_swing_miss1.wav");
	addSourceSound(68, "weapons/knife/knife_swing_miss2.wav");

	//machete
	addSourceSound(69, "weapons/machete/machete_deploy_1.wav");
	addSourceSound(69, "weapons/machete/machete_impact_flesh1.wav");
	addSourceSound(69, "weapons/machete/machete_impact_flesh2.wav");
	addSourceSound(69, "weapons/machete/machete_impact_world1.wav");
	addSourceSound(69, "weapons/machete/machete_impact_world2.wav");
	addSourceSound(69, "weapons/machete/machete_swing_miss1.wav");
	addSourceSound(69, "weapons/machete/machete_swing_miss2.wav");

	//pitchfork
	addSourceSound(70, "weapons/pitchfork/pitchfork_deploy_1.wav");
	addSourceSound(70, "weapons/pitchfork/pitchfork_impact_flesh1.wav");
	addSourceSound(70, "weapons/pitchfork/pitchfork_impact_flesh2.wav");
	addSourceSound(70, "weapons/pitchfork/pitchfork_impact_flesh3.wav");
	addSourceSound(70, "weapons/pitchfork/pitchfork_impact_flesh4.wav");
	addSourceSound(70, "weapons/pitchfork/pitchfork_impact_world1.wav");
	addSourceSound(70, "weapons/pitchfork/pitchfork_impact_world2.wav");
	addSourceSound(70, "weapons/pitchfork/pitchfork_impact_world3.wav");
	addSourceSound(70, "weapons/pitchfork/pitchfork_impact_world4.wav");
	addSourceSound(70, "weapons/pitchfork/pitchfork_swing_miss1.wav");
	addSourceSound(70, "weapons/pitchfork/pitchfork_swing_miss2.wav");


	//shovel
	addSourceSound(72, "weapons/shovel/shovel_deploy_1.wav");
	addSourceSound(72, "weapons/shovel/shovel_impact_flesh1.wav");
	addSourceSound(72, "weapons/shovel/shovel_impact_world1.wav");
	addSourceSound(72, "weapons/shovel/shovel_impact_world2.wav");
	addSourceSound(72, "weapons/shovel/shovel_impact_flesh2.wav");
	addSourceSound(72, "weapons/shovel/shovel_impact_flesh3.wav");
	addSourceSound(72, "weapons/shovel/shovel_impact_flesh4.wav");
	addSourceSound(72, "weapons/shovel/shovel_swing_miss1.wav");
	addSourceSound(72, "weapons/shovel/shovel_swing_miss2.wav");

	//tonfa
	addSourceSound(73, "weapons/tonfa/tonfa_deploy_1.wav");
	addSourceSound(73, "weapons/tonfa/melee_tonfa_01.wav");
	addSourceSound(73, "weapons/tonfa/melee_tonfa_02.wav");
	addSourceSound(73, "weapons/tonfa/tonfa_impact_world1.wav");
	addSourceSound(73, "weapons/tonfa/tonfa_impact_world2.wav");
	addSourceSound(73, "weapons/tonfa/tonfa_swing_miss1.wav");
	addSourceSound(73, "weapons/tonfa/tonfa_swing_miss2.wav");

	rebuildMatchIndex();
}
