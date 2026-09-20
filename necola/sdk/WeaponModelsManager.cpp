#include "./utils/WeaponModelsManager.h"
#include <fstream>
#include <sstream>
#include <iostream>
#include <algorithm>
#include <utility>


const std::vector<int> WeaponModelsManager::EmptyAvailablePolys;


bool WeaponModelsManager::initializeFromJson(const json& jsonData) {
	weaponPolymorphisCount.clear();
	clearAvailablePolys();
	ammoModelPolyMap.clear();
	if(jsonData.is_array()) {
		if(!jsonData.empty()){
			for(const auto& element : jsonData) {
				int weaponId = element.value("id", 0);
				int polymorphism = element.value("polymorphism", 0);
				if( polymorphism != 0 ) {
					weaponPolymorphisCount[weaponId] = polymorphism;
				}
				if(weaponId == 80 && element.contains("ammoModels")) {
					for(const auto& [modelPath, polyArray] : element["ammoModels"].items()) {
						ammoModelPolyMap[modelPath] = polyArray.get<std::vector<int>>();
					}
				}
			}
			return true;
		}
		
	}
	return false;
}

bool WeaponModelsManager::initializeFromJsonFile(const std::string& filename) {
	try {
		std::ifstream file(filename);
		if (!file.is_open()) {
			return false;
		}
		json jsonData;
		file >> jsonData;
		file.close();
		return initializeFromJson(jsonData);
	} catch (const std::exception& e) {
		return false;
	}
}


json WeaponModelsManager::toJson() const {
	json result;

	return result;
}

void WeaponModelsManager::clear() {

}

bool WeaponModelsManager::saveToJsonFile(const std::string& filename, bool prettyPrint) const {
	try {
		std::ofstream file(filename);
		if (!file.is_open()) {
			std::cerr << "Error opening file for writing: " << filename << std::endl;
			return false;
		}
		
		if (prettyPrint) {
			file << toJson().dump(4);
		} else {
			file << toJson().dump();
		}
		
		file.close();
		return true;
	} catch (const std::exception& e) {
		return false;
	}
}

bool WeaponModelsManager::loadConfig(){
	return false;
}



bool WeaponModelsManager::hasCandidatePolymorphisms(int weaponId) const {
	return weaponPolymorphisCount.find(weaponId) != weaponPolymorphisCount.end();
}

bool WeaponModelsManager::hasPolymorphis(int weaponId) const {
	return !getAvailablePolys(weaponId).empty();
}

bool WeaponModelsManager::isPolyAvailable(int weaponId, int poly) const {
	const std::vector<int>& polys = getAvailablePolys(weaponId);
	return std::binary_search(polys.begin(), polys.end(), poly);
}

const std::vector<int>& WeaponModelsManager::getAvailablePolys(int weaponId) const {
	auto it = availablePolysByWeapon.find(weaponId);
	if(it != availablePolysByWeapon.end()) {
		return it->second;
	}
	return EmptyAvailablePolys;
}

void WeaponModelsManager::setAvailablePolys(int weaponId, std::vector<int> polys) {
	const auto candidateIt = weaponPolymorphisCount.find(weaponId);
	const int candidateMax = candidateIt != weaponPolymorphisCount.end() ? candidateIt->second : 0;

	polys.erase(std::remove_if(polys.begin(), polys.end(), [candidateMax](int poly) {
		return poly < 1 || poly > candidateMax;
	}), polys.end());
	std::sort(polys.begin(), polys.end());
	polys.erase(std::unique(polys.begin(), polys.end()), polys.end());

	if(polys.empty()) {
		availablePolysByWeapon.erase(weaponId);
		return;
	}
	availablePolysByWeapon[weaponId] = std::move(polys);
}

void WeaponModelsManager::clearAvailablePolys() {
	availablePolysByWeapon.clear();
}

int WeaponModelsManager::nextAvailablePoly(int weaponId, int current, bool allowDefault) const {
	const std::vector<int>& polys = getAvailablePolys(weaponId);
	if(polys.empty()) {
		return 0;
	}

	if(current == 0) {
		return polys.front();
	}

	auto next = std::upper_bound(polys.begin(), polys.end(), current);
	if(next != polys.end()) {
		return *next;
	}
	return allowDefault ? 0 : polys.front();
}

bool WeaponModelsManager::containsEntity(int entityId) {
	return entityPolymorphis.find(entityId) != entityPolymorphis.end();
}

int WeaponModelsManager::getPolyByEntityID(int entityId) {
	if(containsEntity(entityId)) {
		return entityPolymorphis[entityId];
	}
	return 0;
}

int WeaponModelsManager::selectPolymorphism(int weaponId) {
	const std::vector<int>& polys = getAvailablePolys(weaponId);
	if(!polys.empty()) {
		const int selection = rand_int(0, static_cast<int>(polys.size()));
		return selection == 0 ? 0 : polys[selection - 1];
	}
	return 0;
}

void WeaponModelsManager::resetChapterRandomSelections() {
	chapterRandomSelections.clear();
	// Pre-select from each candidate weapon's currently validated poly set.
	for(const auto& [weaponId, unusedCandidateMax] : weaponPolymorphisCount) {
		(void)unusedCandidateMax;
		chapterRandomSelections[weaponId] = selectPolymorphism(weaponId);
	}
}

int WeaponModelsManager::selectPolymorphismChapterMode(int weaponId) {
	auto it = chapterRandomSelections.find(weaponId);
	if(it != chapterRandomSelections.end()) {
		if(it->second == 0 || isPolyAvailable(weaponId, it->second)) {
			return it->second;
		}
		chapterRandomSelections.erase(it);
	}

	const int poly = selectPolymorphism(weaponId);
	chapterRandomSelections[weaponId] = poly;
	return poly;
}

void WeaponModelsManager::updateChapterSelection(int weaponId, int poly) {
	chapterRandomSelections[weaponId] = (poly == 0 || isPolyAvailable(weaponId, poly)) ? poly : 0;
}

void WeaponModelsManager::addEntity(int entityId, int poly) {
	entityPolymorphis[entityId] = poly;
}

void WeaponModelsManager::removeEntity(int entityId) {
	entityPolymorphis.erase(entityId);
}

void WeaponModelsManager::clearEntity() {
	entityPolymorphis.clear();
}

// void WeaponModelsManager::backupLocalWeapon(int weaponSlot, int poly) {
// 	backupEntityPolymorphis[entityId] = poly;
// }

// void WeaponModelsManager::restoreLocalWeapon() {
// 	clearEntity();
// 	for(auto it = backupEntityPolymorphis.begin(); it != backupEntityPolymorphis.end(); ++it) {
// 		if(it->second != -1) {
// 			entityPolymorphis[it->first] = it->second;
// 		}
		
// 	}
// }


int WeaponModelsManager::getPolyIndexBySourceIndex(int modelIndex, int poly) {
	if(sourceModelIndexPolymorphis.find(modelIndex) != sourceModelIndexPolymorphis.end()) {
		// PolymorphisModelIndex polymorphisModelIndex = sourceModelIndexPolymorphis[modelIndex];
		PolymorphisModelIndex& polymorphisModelIndex = sourceModelIndexPolymorphis[modelIndex];
		if(polymorphisModelIndex.find(poly) != polymorphisModelIndex.end()) {
			return polymorphisModelIndex[poly];
		}

		// Direct lookup failed. modelIndex may be a necola variant index from a previous
		// poly application. Recover the original source index via the poly=0 reverse mapping.
		if(poly != 0 && polymorphisModelIndex.find(0) != polymorphisModelIndex.end()) {
			int sourceIndex = polymorphisModelIndex[0];
			auto itSource = sourceModelIndexPolymorphis.find(sourceIndex);
			if(itSource != sourceModelIndexPolymorphis.end()) {
				PolymorphisModelIndex& sourcePolymorphis = itSource->second;
				if(sourcePolymorphis.find(poly) != sourcePolymorphis.end()) {
					return sourcePolymorphis[poly];
				}
			}
			return sourceIndex;
		}
	}
	return modelIndex;
}

void WeaponModelsManager::addModelIndex(int sourceModelIndex, int poly, int necolaModelIndex) {
	sourceModelIndexPolymorphis[sourceModelIndex][poly] = necolaModelIndex;
}

void WeaponModelsManager::clearModelIndex() {
	sourceModelIndexPolymorphis.clear();
}


bool WeaponModelsManager::hasModelName(int weaponId) {
	return weaponModelMap.find(weaponId) != weaponModelMap.end();
}

const std::vector<std::string>& WeaponModelsManager::getModelNames(int weaponId) {
	return weaponModelMap.at(weaponId);
}

bool WeaponModelsManager::hasPrecache(int playerEntityId, int weaponId) {
	if(userPolymorphisPrecache.find(playerEntityId) != userPolymorphisPrecache.end()) {
		WeaponPolymorphisPrecache weaponPolymorphisPrecache = userPolymorphisPrecache[playerEntityId];
		if(weaponPolymorphisPrecache.find(weaponId) != weaponPolymorphisPrecache.end()) {
			return true;
		}
	}
	return false;
}


void WeaponModelsManager::addPrecache(int playerEntityId, int weaponId, int poly ) {
	if(poly != 0 && !isPolyAvailable(weaponId, poly)) {
		poly = 0;
	}
	userPolymorphisPrecache[playerEntityId][weaponId] = poly;
}

int WeaponModelsManager::popPrecache(int playerEntityId, int weaponId) {
	int poly = 0;
	
	WeaponPolymorphisPrecache& weaponPolymorphisPrecache = userPolymorphisPrecache[playerEntityId];
	poly = weaponPolymorphisPrecache[weaponId];
	weaponPolymorphisPrecache.erase(weaponId);
	
	return poly;
}

void WeaponModelsManager::clearPrecache() {
	userPolymorphisPrecache.clear();
}
