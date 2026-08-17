
#include "ModPolymorphism.h"
#include "AddonVPKLoader.h"
#include "../../Vars.h"
#include <string>
#include <cstdio>
#include <cstring>
#include <spdlog/spdlog.h>

int ModPolymorphism::SelectPolyByMode(int weaponId) const {
	int poly = 0;
	if(m_activePolyMode == 2 || m_activePolyMode == 3) {
		poly = G::WeaponPoly.selectPolymorphismChapterMode(weaponId);
	} else {
		poly = G::WeaponPoly.selectPolymorphism(weaponId);
	}

	if(m_activeNoDefaultVModel && poly == 0
	   && G::WeaponPoly.hasPolymorphis(weaponId)
	   && G::WeaponPoly.hasModelName(weaponId)) {
		int maxCount = G::WeaponPoly.weaponPolymorphisCount[weaponId];
		if(maxCount > 0) {
			poly = G::WeaponPoly.rand_int(1, maxCount);
			if(m_activePolyMode == 2 || m_activePolyMode == 3) {
				G::WeaponPoly.updateChapterSelection(weaponId, poly);
			}
		}
	}
	return poly;
}

void ModPolymorphism::ApplyPendingPolyMode() {
	switch (G::Vars.modelPolymorphismMode) {
		case 3:
			m_activePolyMode = 3;
			break;
		case 2:
			m_activePolyMode = 2;
			break;
		case 1:
		default:
			m_activePolyMode = 1;
			break;
	}
	m_activeNoWorldModelReplace = G::Vars.modelPolymorphismNoWorldModelReplace;
	m_activeNoDefaultVModel = G::Vars.modelPolymorphismNoDefaultVModel;
}

int ModPolymorphism::GetActivePolyMode() const {
	return m_activePolyMode;
}

bool ModPolymorphism::IsNoWorldModelReplace() const {
	return m_activeNoWorldModelReplace;
}

bool ModPolymorphism::IsNoDefaultVModel() const {
	return m_activeNoDefaultVModel;
}

int ModPolymorphism::ReadSvPureValue() const {
	HMODULE hEngine = GetModuleHandleA("engine.dll");
	if (!hEngine) {
		return 0;
	}
	return *reinterpret_cast<int*>(reinterpret_cast<uintptr_t>(hEngine) + 0x64530C);
}

void ModPolymorphism::UpdateEnableState() {
	if (!G::Vars.enableModelPolymorphism) {
		m_enabled = false;
		return;
	}
	int svPure = ReadSvPureValue();
	if (svPure < 0 || svPure > 2) {
		m_enabled = true;
		return;
	}
	if (svPure != 0) {
		m_enabled = false;
		return;
	}
	m_enabled = true;
}

bool ModPolymorphism::IsEnabled() const {
	return m_enabled;
}

void ModPolymorphism::NextLocalWeaponPoly() {
	if(!G::Vars.enableModelPolymorphism || !m_enabled) {
		return;
	}
	if(m_activePolyMode != 1 && m_activePolyMode != 3) {
		return;
	}
	if(!I::EngineClient || !I::ClientEntityList || !I::ModelInfo) {
		return;
	}
	if(!I::EngineClient->IsConnected() || !I::EngineClient->IsInGame()) {
		return;
	}

	C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
	if(!pLocal || pLocal->deadflag()) {
		return;
	}

	C_TerrorWeapon* pWeapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
	if(!pWeapon) {
		return;
	}
	if(!pLocal->CanAttackFull()) {
		return;
	}
	if(!pWeapon->CanPrimaryAttack()) {
		return;
	}

	if(G::Vars.enableAdsSupport ) {
		if(F::AdsMgr.IsAdsActive()) {
			F::AdsMgr.SilentExitADS();
			F::AdsMgr.SilentExitMixed(false);
		}
		F::AdsMgr.ClearCache();
	}
	if (G::Vars.animSequenceModify) {
		F::SModify.init();
	}
	int weaponId = pWeapon->GetWeaponID();
	if(weaponId == NECOLA_WEAPON_MELEE) {
		const model_t* model = pWeapon->GetModel();
		if(model) {
			weaponId = G::Util.getWeaponIDWithSubtype(I::ModelInfo->GetModelName(model));
		}
	}
	if(weaponId == -1 || !G::WeaponPoly.hasPolymorphis(weaponId)) {
		return;
	}
	int maxPoly = G::WeaponPoly.weaponPolymorphisCount[weaponId];
	if(maxPoly <= 0) {
		return;
	}
	if(maxPoly == 1 && m_activeNoDefaultVModel) {
		return;
	}
	int entIndex = pWeapon->entindex();
	int currentPoly = G::WeaponPoly.containsEntity(entIndex) ? G::WeaponPoly.getPolyByEntityID(entIndex) : 0;

	int nextPoly;
	if (m_activeNoDefaultVModel) {
		if (currentPoly < 1)
			nextPoly = 1;
		else
			nextPoly = (currentPoly >= maxPoly ) ? 1 : (currentPoly + 1);
	} else {
		nextPoly = (currentPoly >= maxPoly) ? 0 : (currentPoly + 1);
	}
	G::WeaponPoly.addEntity(entIndex, nextPoly);
}

void ModPolymorphism::clear() {
	G::WeaponPoly.clearEntity();
	G::WeaponPoly.clearPrecache();
	G::WeaponPoly.clearModelIndex();
}

void ModPolymorphism::clearModel() {
	if (!I::ModelInfo || !U::Offsets.m_dwUnloadModel) {
		spdlog::warn("[ModelPolymorphism::clearModel]UnLoadModel Func Not Find!");
		return;
	}
	for (auto& [keyIndex, polyMap] : G::WeaponPoly.sourceModelIndexPolymorphis) {
		for (auto& [poly, necolaIndex] : polyMap) {
			if (poly <= 0) {
				continue;
			}
			const model_t* model = I::ModelInfo->GetModel(necolaIndex);
			if (model) {
				I::ModelInfo->CModelLoader_UnloadModel(model);
			}
		}
	}
}

void ModPolymorphism::clearWhenMisssonLost() {
	G::WeaponPoly.clearEntity();
	G::WeaponPoly.clearPrecache();
}

void ModPolymorphism::ScanAndLoadAddonVPKs() {
	if(F::AddonVPKMgr.ScanAndLoadAddons()) {
		spdlog::info("[ModelPolymorphism] Addon VPKs processed successfully.");

		if(U::Offsets.m_dwConColorMsg) {
			Color colorRed = {255, 50, 50, 255};
			Color colorGreen = {50, 255, 50, 255};
			Color colorBlue = {100, 200, 255, 255};
			Color colorWhite = {255, 255, 255, 255};
			char buf[128];
			snprintf(buf, sizeof(buf), "VPK Count: [%d]", F::AddonVPKMgr.GetProcessedVPKCount());
			F::CmdMgr.PublicConColorMsg(colorRed, "\n-----------------------------------------------------\n");
			F::CmdMgr.PublicConColorMsg(colorRed, "Necola Mod Loaded!  ");
			F::CmdMgr.PublicConColorMsg(colorGreen, "Necola Mod Loaded!  ");
			F::CmdMgr.PublicConColorMsg(colorBlue, "Necola Mod Loaded!\n");
			F::CmdMgr.PublicConColorMsg(colorWhite, buf);
			F::CmdMgr.PublicConColorMsg(colorRed, "\n-----------------------------------------------------\n");
		}
	}
}




void ModPolymorphism::LoadModel() {
	bool loadPolyInfo = G::WeaponPoly.initializeFromJsonFile("necola/modPolymorphismData.json");
	if(!loadPolyInfo) {
		spdlog::info("[ModelPolymorphis]LevelInitPreEntity->initializeFromJsonFile fail. feature disabled.");
		G::Vars.enableModelPolymorphism = false;
		m_enabled = false;
	} else {
		bool chapterMode = (m_activePolyMode == 2);
		if(m_activePolyMode == 2 || m_activePolyMode == 3) {
			G::WeaponPoly.resetChapterRandomSelections();
			if(m_activeNoDefaultVModel) {
				for(auto& wIt : G::WeaponPoly.weaponPolymorphisCount) {
					int wId = wIt.first;
					if(G::WeaponPoly.selectPolymorphismChapterMode(wId) == 0
					   && G::WeaponPoly.hasModelName(wId)
					   && wIt.second > 0) {
						G::WeaponPoly.updateChapterSelection(wId, G::WeaponPoly.rand_int(1, wIt.second));
					}
				}
			}
		}

		INetworkStringTable* pModelPrecache = I::NetworkStringTable->FindTable("modelprecache");
		if(pModelPrecache) {
			const char* gamePath = I::EngineClient->GetGameDirectory();
			std::string cachePath = std::string(gamePath) + "\\addons\\necola\\cache";
			I::FileSystem->AddSearchPath(cachePath.c_str(), "GAME", PATH_ADD_TO_TAIL);
			for(auto it = G::WeaponPoly.weaponPolymorphisCount.begin(); it != G::WeaponPoly.weaponPolymorphisCount.end(); ++it) {
				int weaponID = it->first;
				if(G::WeaponPoly.hasModelName(weaponID)) {
					int chapterSelectedPoly = chapterMode ? G::WeaponPoly.selectPolymorphismChapterMode(weaponID) : 0;
					const std::vector<std::string> modelNames = G::WeaponPoly.getModelNames(weaponID);
					for(std::string name: modelNames) {
						if(m_activeNoWorldModelReplace && name.find("w_") != std::string::npos && weaponID != NECOLA_LASER) {
							continue;
						}
						int sourceModexIndex = I::ModelInfo->GetModelIndex(name.c_str());
						if(sourceModexIndex > 0) {
							for(int polyNum = 1; polyNum <= it->second ; polyNum ++) {
								if(chapterMode && polyNum != chapterSelectedPoly) {
									continue;
								}

								std::string necolaModelName = G::Util.convertToNecolaModelName(name.c_str(), polyNum);
								if(I::FileSystem && !I::FileSystem->FileExists(necolaModelName.c_str(), "GAME")) {
									//spdlog::warn("[ModelPolymorphism] Model file not found [{}], using original model.", necolaModelName);
									G::WeaponPoly.addModelIndex(sourceModexIndex, polyNum, sourceModexIndex);
									continue;
								}
								const model_t* modelt = I::ModelInfo->FindOrLoadModel(necolaModelName.c_str());
								if(modelt) {
									pModelPrecache->AddString(false, necolaModelName.c_str());
									// spdlog::info("LevelInitPreEntity I::ModelInfo->FindOrLoadModel [{}] fail.", necolaModelName);
								} else {
									//spdlog::warn("LevelInitPreEntity I::ModelInfo->FindOrLoadModel [{}] fail.", necolaModelName);
								}

								int necolaModelIndex = I::ModelInfo->GetModelIndex(necolaModelName.c_str());
								if(necolaModelIndex > 0) {
									G::WeaponPoly.addModelIndex(sourceModexIndex, polyNum, necolaModelIndex);
									G::WeaponPoly.addModelIndex(necolaModelIndex, 0, sourceModexIndex);
								} else {
									//spdlog::warn("LevelInitPreEntity I::ModelInfo->GetModelIndex [{}] fail. use default model index.", necolaModelName);
									G::WeaponPoly.addModelIndex(sourceModexIndex, polyNum, sourceModexIndex);
								}
							}
						}
					}
				}
			}
		}

	}
}

void ModPolymorphism::RegisterNclQcParticles() {
		if (!G::Vars.shootingParticlesFXChange) return;
		if (!G::Vars.enableModelPolymorphism || !m_enabled) return;

		for (auto it = G::WeaponPoly.weaponPolymorphisCount.begin(); it != G::WeaponPoly.weaponPolymorphisCount.end(); ++it) {
			int weaponID = it->first;
			if (!G::WeaponPoly.hasModelName(weaponID)) continue;

			if (!G::Util.isTracerChangerSupportWeaponID(weaponID)) continue;

			const std::vector<std::string> modelNames = G::WeaponPoly.getModelNames(weaponID);
			for (const std::string& name : modelNames) {
				if (name.find("v_models") == std::string::npos) continue;

				int sourceModexIndex = I::ModelInfo->GetModelIndex(name.c_str());
				if (sourceModexIndex <= 0) continue;

				for (int polyNum = 1; polyNum <= it->second; polyNum++) {
					std::string necolaModelName = G::Util.convertToNecolaModelName(name.c_str(), polyNum);

					int necolaModelIndex = I::ModelInfo->GetModelIndex(necolaModelName.c_str());
					if (necolaModelIndex <= 0) continue;

					if (G::Particle.isEmptyCustomQcTracer(necolaModelIndex)
						|| G::Particle.isEmptyCustomQcMuzzle(necolaModelIndex)
						|| G::Particle.hasTracersQc(necolaModelIndex)
						|| G::Particle.hasMuzzleQc(necolaModelIndex)) {
						continue;
					}

					const model_t* qcModel = I::ModelInfo->GetModel(necolaModelIndex);
					if (!qcModel) continue;

					bool emptyQcTracerFlag = true;
					bool emptyQcMuzzleFlag = true;
					const char* kvText = I::ModelInfo->GetModelKeyValueText(qcModel);
					if (kvText && strcmp(kvText, "") != 0) {
						KeyValues* pKeyVals = G::KeyVals.MNew();
						if (pKeyVals) {
							G::KeyVals.Init(pKeyVals, necolaModelName.c_str());

							if (G::KeyVals.LoadFromBuffer(pKeyVals, (int)necolaModelName.c_str(), necolaModelName.c_str(), kvText, 0, 0)) {

								const char* tracerTmp = G::KeyVals.GetString(pKeyVals, "necola_tracer", "error");
								if (tracerTmp && strcmp(tracerTmp, "error") != 0 && tracerTmp[0] != '\0') {
									G::Particle.addSourceQcTracers(necolaModelIndex, tracerTmp);
									emptyQcTracerFlag = false;
								}

								const char* muzzleTmp = G::KeyVals.GetString(pKeyVals, "necola_muzzle", "error");
								if (muzzleTmp && strcmp(muzzleTmp, "error") != 0 && muzzleTmp[0] != '\0') {
									G::Particle.addSourceQcMuzzle(necolaModelIndex, muzzleTmp);
									emptyQcMuzzleFlag = false;
								}

							}
						}
						pKeyVals = nullptr;
					}
					if (emptyQcTracerFlag) {
						G::Particle.addEmptyCustomQcTracerModelIndex(necolaModelIndex);
					}
					if (emptyQcMuzzleFlag) {
						G::Particle.addEmptyCustomQcMuzzleModelIndex(necolaModelIndex);
					}
				}
			}
		}
	}

void ModPolymorphism::PrecacheSound() {
	if(!I::EngineSound) {
		return;
	}
	if(I::SoundEmitterSystemBase) {
		if(I::FileSystem && I::FileSystem->FileExists("scripts\\game_sounds_necola.txt", "GAME")) {
			//spdlog::info("ModPolymorphism::PrecacheSound  AddSoundsFromFile");
			I::SoundEmitterSystemBase->AddSoundsFromFileOffset("scripts\\game_sounds_necola.txt");
		}

	}

}


void ModPolymorphism::PrecacheNecolaSound() {
	if(!I::EngineSound) {
		return;
	}
	if(I::SoundEmitterSystemBase) {
		FileFindHandle_t findHandle;
		const char* pFilename = I::FileSystem->FindFirst("scripts/necola_sound_*.txt", &findHandle);
		while (pFilename)
		{
			char fullPath[256];
			snprintf(fullPath, sizeof(fullPath), "scripts/%s", pFilename);
			I::SoundEmitterSystemBase->AddSoundsFromFileOffset(fullPath);
			pFilename = I::FileSystem->FindNext(findHandle);
		}
		I::FileSystem->FindClose(findHandle);
	}

}

void ModPolymorphism::CacheEntityPolyInVGui() {
	if (!I::EngineClient->IsInGame()) {
		return;
	}
	for (int n = 1; n < (I::ClientEntityList->GetMaxEntities() + 1); n++) {
		C_BaseEntity* pEntity = I::ClientEntityList->GetClientEntity(n)->As<C_BaseEntity*>();
		if (!pEntity || pEntity->IsDormant()) {
			continue;
		}
		int entIndex = pEntity->entindex();
		if(G::WeaponPoly.containsEntity(entIndex)) {
			continue;
		}
		ClientClass* pCC = pEntity->GetClientClass();
		if(pCC) {
			switch(pCC->m_ClassID) {
				case CTerrorMeleeWeapon:
					{
						const model_t* model = pEntity->GetModel();
						if(model) {
							int weaponId = G::Util.getWeaponIDWithSubtype(I::ModelInfo->GetModelName(model));
							if(G::WeaponPoly.hasPolymorphis(weaponId)) {
								int poly = SelectPolyByMode(weaponId);

								C_BaseCombatWeapon* pCombatWeapon = pEntity->MyCombatWeaponPointer();
								C_BaseCombatCharacter* weaponOwner = pCombatWeapon->m_hOwner()->As<C_BaseCombatCharacter*>();
								if(weaponOwner) {
									int playerEntityId = weaponOwner->entindex();
									if(G::WeaponPoly.hasPrecache(playerEntityId, weaponId)) {
										poly = G::WeaponPoly.popPrecache(playerEntityId, weaponId);
									}
								}

								G::WeaponPoly.addEntity(entIndex, poly);
							}
						}
						break;
					}
				case CWeaponSpawn:
					{
						C_WeaponSpawn* weaponSpawnEntity = pEntity->As<C_WeaponSpawn*>();
						int weaponId = weaponSpawnEntity->GetWeaponID();
						//spdlog::info("[ModPoly] CacheEntityPolyInVGui: CWeaponSpawn [{}]", weaponId);
						if(weaponId == NECOLA_WEAPON_MELEE) {
							const model_t* model = pEntity->GetModel();
							if(model) {
								weaponId = G::Util.getWeaponIDWithSubtype(I::ModelInfo->GetModelName(model));
							}
						}
						if(G::WeaponPoly.hasPolymorphis(weaponId)){
							int poly = SelectPolyByMode(weaponId);
							G::WeaponPoly.addEntity(entIndex, poly);
						}
						break;
					}
				case CBaseUpgradeItem:
					{
						const model_t* model = pEntity->GetModel();
						if(model) {
							const char* modelName = I::ModelInfo->GetModelName(model);
							if(modelName) {
								// spdlog::info("[ModPoly] modelName:[{}] ", modelName);
								if(strstr(modelName, "exploding_ammo") == 0) {
									if(G::WeaponPoly.hasPolymorphis(NECOLA_WEAPON_UPGRADEPACK_EXPLOSIVE_PROP)) {
										int poly = SelectPolyByMode(NECOLA_WEAPON_UPGRADEPACK_EXPLOSIVE_PROP);
										G::WeaponPoly.addEntity(entIndex, poly);
									}
								}
								else if(strstr(modelName, "incendiary_ammo") == 0) {
									if(G::WeaponPoly.hasPolymorphis(NECOLA_WEAPON_UPGRADEPACK_INCENDIARY_PROP)) {
										int poly = SelectPolyByMode(NECOLA_WEAPON_UPGRADEPACK_INCENDIARY_PROP);
										G::WeaponPoly.addEntity(entIndex, poly);
									}
								}
								else if(strstr(modelName, "w_laser_sights") == 0) {
									// spdlog::info("[ModPoly] hasPoly:[{}]", G::WeaponPoly.hasPolymorphis(NECOLA_LASER));
									if(G::WeaponPoly.hasPolymorphis(NECOLA_LASER)) {
										int poly = SelectPolyByMode(NECOLA_LASER);
										G::WeaponPoly.addEntity(entIndex, poly);
									}
								}
							}
						}

						break;
					}
				case CWeaponAmmoSpawn:
					{
						if(G::WeaponPoly.hasPolymorphis(NECOLA_AMMOSPAWN)
						   && !G::WeaponPoly.containsEntity(entIndex)) {
							const model_t* model = pEntity->GetModel();
							if(model) {
								std::string modelPath = I::ModelInfo->GetModelName(model);
								if(!modelPath.empty()) {
									if(G::WeaponPoly.ammoModelPolyMap.empty()) {
										int poly = SelectPolyByMode(NECOLA_AMMOSPAWN);
										G::WeaponPoly.addEntity(entIndex, poly);
									} else {
										auto it = G::WeaponPoly.ammoModelPolyMap.find(modelPath);
										if(it != G::WeaponPoly.ammoModelPolyMap.end() && !it->second.empty()) {
											const auto& valid = it->second;
											int idx = G::WeaponPoly.rand_int(0, (int)valid.size());
											int poly = (idx == 0) ? 0 : valid[idx - 1];
											G::WeaponPoly.addEntity(entIndex, poly);
										}
									}
								}
							}
						}
						break;
					}
				case CPistol:
				case CSubMachinegun:
				case CPumpShotgun:
				case CAutoShotgun:
				case CAssaultRifle:
				case CSniperRifle:
				case CSMG_Silenced:
				case CShotgun_Chrome:
				case CRifle_Desert:
				case CSniper_Military:
				case CShotgun_SPAS:
				case CFirstAidKit:
				case CMolotov:
				case CPipeBomb:
				case CPainPills:
				case CChainsaw:
				case CGrenadeLauncher:
				case CItem_Adrenaline:
				case CItemDefibrillator:
				case CItem_VomitJar:
				case CRifle_AK47:
				case CMagnumPistol:
				case CSMG_MP5:
				case CItemUpgradePackIncendiary:
				case CItemUpgradePackExplosive:
				case CRifle_SG552:
				case CSniper_AWP:
				case CSniper_Scout:
				case CRifle_M60:
					{
						int currentWeaponId = G::Util.entityClassID2WeaponID(pCC->m_ClassID);
						if(G::WeaponPoly.hasPolymorphis(currentWeaponId)){
							int poly = SelectPolyByMode(currentWeaponId);
							G::WeaponPoly.addEntity(entIndex, poly);

						}
						break;
					}
				default:
					{
						break;
					}
			}

		}


	}
}

void ModPolymorphism::CacheEntityPolyInCreated(C_BaseEntity* pEntity) {
	if(pEntity->entindex() != -1) {
		if(pEntity->IsBaseCombatWeapon()) {
			C_BaseCombatWeapon* pCombatWeapon = pEntity->MyCombatWeaponPointer();
			if(pCombatWeapon) {

				int entIndex = pEntity->entindex();
				ClientClass* pCC = pEntity->GetClientClass();
				int currentWeaponId = G::Util.entityClassID2WeaponID(pCC->m_ClassID);
				if(G::WeaponPoly.hasPolymorphis(currentWeaponId)){
					int poly = SelectPolyByMode(currentWeaponId);
					G::WeaponPoly.addEntity(entIndex, poly);

				}
			}
		} else {
			ClientClass* pCC = pEntity->GetClientClass();
			if (pCC) {
				int entIndex = pEntity->entindex();
				switch(pCC->m_ClassID) {
					case CWeaponAmmoSpawn:
						{
							if(G::WeaponPoly.hasPolymorphis(NECOLA_AMMOSPAWN)) {
								const model_t* model = pEntity->GetModel();
								if(model) {
									std::string modelPath = I::ModelInfo->GetModelName(model);
									if(G::WeaponPoly.ammoModelPolyMap.empty()) {
										G::WeaponPoly.addEntity(entIndex, SelectPolyByMode(NECOLA_AMMOSPAWN));
									} else {
										auto it = G::WeaponPoly.ammoModelPolyMap.find(modelPath);
										if(it != G::WeaponPoly.ammoModelPolyMap.end() && !it->second.empty()) {
											const auto& valid = it->second;
											int idx = G::WeaponPoly.rand_int(0, (int)valid.size());
											int poly = (idx == 0) ? 0 : valid[idx - 1];
											G::WeaponPoly.addEntity(entIndex, poly);
										}
									}
								}
							}
							break;
						}
					case CMolotovProjectile:
						{
							if(G::WeaponPoly.hasPolymorphis(NECOLA_WEAPON_MOLOTOV)) {
								int poly = SelectPolyByMode(NECOLA_WEAPON_MOLOTOV);
								G::WeaponPoly.addEntity(entIndex, poly);
							}
							break;
						}
					case CPipeBombProjectile:
						{
							if(G::WeaponPoly.hasPolymorphis(NECOLA_WEAPON_PIPEBOMB)) {
								int poly = SelectPolyByMode(NECOLA_WEAPON_PIPEBOMB);
								G::WeaponPoly.addEntity(entIndex, poly);
							}
							break;
						}
					case CVomitJarProjectile:
						{
							if(G::WeaponPoly.hasPolymorphis(NECOLA_WEAPON_VOMITJAR)) {
								int poly = SelectPolyByMode(NECOLA_WEAPON_VOMITJAR);
								G::WeaponPoly.addEntity(entIndex, poly);
							}
							break;
						}

					default:
						break;
				}
			}
		}
	}
}

void ModPolymorphism::CacheEntityPolyInSpawnerGiveItem(int userid, const char* itemName, int spawner) {
	if(G::WeaponPoly.containsEntity(spawner)) {
		int poly = G::WeaponPoly.getPolyByEntityID(spawner);
		int weaponId = G::Util.getWeaponIDByWeaponName(itemName);
		if(weaponId != -1) {
			if(strcmp(itemName, "weapon_melee") == 0) {
				weaponId = -1;
				C_BaseEntity* spawnerEntity = I::ClientEntityList->GetClientEntity(spawner)->As<C_BaseEntity*>();
				if (spawnerEntity) {
					int modelIndex = spawnerEntity->m_nModelIndex();
					const model_t* spawnModel = I::ModelInfo->GetModel(modelIndex);
					if (spawnModel) {
						const char* modelName = I::ModelInfo->GetModelName(spawnModel);
						weaponId = G::Util.getWeaponIDWithSubtype(modelName);
					}
				}

			}
			if(weaponId != -1) {
				int userEntityIndex = I::EngineClient->GetPlayerForUserID(userid);
				G::WeaponPoly.addPrecache(userEntityIndex, weaponId, poly);

			}
		}
	}
}

void ModPolymorphism::ModifyEntityPolyPerFrame() {

	for(auto it = G::WeaponPoly.entityPolymorphis.begin(); it != G::WeaponPoly.entityPolymorphis.end(); ++it) {
		int entIndex = it->first;
		C_BaseEntity* pEntity = I::ClientEntityList->GetClientEntity(entIndex)->As<C_BaseEntity*>();
		if (!pEntity) {
			continue;
		}
		ClientClass* pCC = pEntity->GetClientClass();
		if(pEntity->IsBaseCombatWeapon()){
			C_BaseCombatWeapon* pCombatWeapon = pEntity->MyCombatWeaponPointer();
			if(pCombatWeapon) {
				int poly = it->second;
				if(pCombatWeapon->m_hOwner()) {
					int currentWeaponId = G::Util.entityClassID2WeaponID(pCC->m_ClassID);
					if(currentWeaponId != NECOLA_WEAPON_MELEE) {
						C_BaseCombatCharacter* weaponOwner = pCombatWeapon->m_hOwner()->As<C_BaseCombatCharacter*>();
						if(weaponOwner) {
							int playerEntityId = weaponOwner->entindex();
							if(G::WeaponPoly.hasPrecache(playerEntityId, currentWeaponId)) {
								poly = G::WeaponPoly.popPrecache(playerEntityId, currentWeaponId);
								G::WeaponPoly.addEntity(entIndex, poly);
							}
						}
					}

				}
				int sourceIViewModelIndex = pCombatWeapon->m_iViewModelIndex();
				int sourceIWorldModelIndex = pCombatWeapon->m_iWorldModelIndex();
				int sourceNModelIndex = pCombatWeapon->m_nModelIndex();


				int newIViewModelIndex = G::WeaponPoly.getPolyIndexBySourceIndex(sourceIViewModelIndex, poly);
				int newIWorldModelIndex = G::WeaponPoly.getPolyIndexBySourceIndex(sourceIWorldModelIndex, poly);
				int newNModelIndex = G::WeaponPoly.getPolyIndexBySourceIndex(sourceNModelIndex, poly);

				if(!m_activeNoWorldModelReplace) {
					pCombatWeapon->m_iWorldModelIndex() = newIWorldModelIndex;
				}
				pCombatWeapon->m_iViewModelIndex() = newIViewModelIndex;
				pCombatWeapon->m_nModelIndex() = newNModelIndex;

			}

		}
		else {
			int poly = it->second;
			if(poly > 0) {
				if(pCC) {
					int classId = pCC->m_ClassID;
					if(classId != CWeaponSpawn
					   && classId != CBaseUpgradeItem
					   && classId != CWeaponAmmoSpawn
					   && classId != CMolotovProjectile
					   && classId != CPipeBombProjectile
					   && classId != CVomitJarProjectile) {
						continue;
					}
				}
				int modelIndex = pEntity->m_nModelIndex();
				if(m_activeNoWorldModelReplace && pCC->m_ClassID == CWeaponSpawn) {
					poly = 0;
				}
				int newModelIndex = G::WeaponPoly.getPolyIndexBySourceIndex(modelIndex, poly);
				if(modelIndex != newModelIndex) {
					pEntity->m_nModelIndex() = newModelIndex;
					pEntity->SetModelInternalOffset(I::ModelInfo->GetModelName(I::ModelInfo->GetModel(newModelIndex)));
				}
			}
		}
	}


}

void ModPolymorphism::SyncViewModelToActiveWeapon() {
	C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
	if( pLocal && !pLocal->deadflag()) {
		C_TerrorWeapon* pWeapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
		if(pWeapon) {
			C_BaseViewModel* pViewModel = pLocal->m_hViewModel()->As<C_BaseViewModel*>();
			if(pViewModel) {
				int sourceIViewModelIndex = pWeapon->m_iViewModelIndex();
				if(pWeapon->GetWeaponID() == NECOLA_WEAPON_PISTOL){
					sourceIViewModelIndex = pWeapon->m_nModelIndex();
				}
				int sourceViewModelIndex = pViewModel->m_nModelIndex();
				if(sourceViewModelIndex == sourceIViewModelIndex) {
					return;
				}

				// Weapon-switch race guard: during a weapon change the active weapon
				// handle may already point at the NEW weapon while its
				// m_iViewModelIndex / m_nModelIndex netvars are not updated yet, so
				// sourceIViewModelIndex can still be the OLD weapon's model.  Forcing
				// it onto the viewmodel would leave the viewmodel showing the previous
				// weapon even though the switch succeeded.  Only write when the weapon's
				// viewmodel model belongs to the same weapon family as the viewmodel's
				// current model (strip _ncl variants and compare base names).  When they
				// differ, the viewmodel is already transitioning (e.g. the server's
				// m_nModelIndex recv applied the new weapon's base model) - skip the
				// sync and let the next frame apply the correct variant.
				const model_t* sourceModel = I::ModelInfo->GetModel(sourceIViewModelIndex);
				const model_t* curViewModelModel = I::ModelInfo->GetModel(sourceViewModelIndex);
				if (!sourceModel || !curViewModelModel) {
					return;
				}
				std::string sourceBase = G::Util.stripNclSuffix(I::ModelInfo->GetModelName(sourceModel));
				std::string curBase = G::Util.stripNclSuffix(I::ModelInfo->GetModelName(curViewModelModel));
				if (sourceBase != curBase) {
					return;
				}

				pViewModel->m_nModelIndex() = sourceIViewModelIndex;
				pViewModel->SetModelInternalOffset(I::ModelInfo->GetModelName(sourceModel));
			}

		}
	}
}

void ModPolymorphism::ModifyLocalPlayerViewModel() {
	SyncViewModelToActiveWeapon();
}
