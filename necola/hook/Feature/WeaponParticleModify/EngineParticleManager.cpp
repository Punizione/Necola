#include "EngineParticleManager.h"
#include "../../Vars.h"
#include <string>
#include <cstring>
#include <cstdint>
#include <windows.h>
#include <spdlog/spdlog.h>

namespace {

// Retail x86 C_BaseAnimating stores its embedded CParticleProperty at +0x2A8.
// Keep this ABI fact next to the guarded call sites instead of scattering raw
// pointer arithmetic through the feature.
constexpr std::uintptr_t RETAIL_PARTICLE_PROPERTY_OFFSET = 0x2A8;

bool IsExecutableClientAddress(std::uintptr_t address) {
	if(!address) return false;
	const HMODULE client = GetModuleHandleA("client.dll");
	if(!client) return false;
	MEMORY_BASIC_INFORMATION memory{};
	if(!VirtualQuery(reinterpret_cast<const void*>(address), &memory, sizeof(memory)))
		return false;
	if(memory.State != MEM_COMMIT || memory.AllocationBase != client
			|| (memory.Protect & (PAGE_GUARD | PAGE_NOACCESS))) return false;
	switch(memory.Protect & 0xff) {
		case PAGE_EXECUTE:
		case PAGE_EXECUTE_READ:
		case PAGE_EXECUTE_READWRITE:
		case PAGE_EXECUTE_WRITECOPY:
			return true;
		default:
			return false;
	}
}

void* GetRetailParticleProperty(C_BaseAnimating* animating) {
	if(!animating) return nullptr;
	const std::uintptr_t address = reinterpret_cast<std::uintptr_t>(animating)
		+ RETAIL_PARTICLE_PROPERTY_OFFSET;
	MEMORY_BASIC_INFORMATION memory{};
	if(!VirtualQuery(reinterpret_cast<const void*>(address), &memory, sizeof(memory)))
		return nullptr;
	if(memory.State != MEM_COMMIT
			|| (memory.Protect & (PAGE_GUARD | PAGE_NOACCESS))) return nullptr;
	return reinterpret_cast<void*>(address);
}

} // namespace

void EngineParticleManager::clear() {
	G::Particle.clear();
	G::Particle.clearSource();
}

void EngineParticleManager::PrecacheParticle() {
	// clear();
	for(auto it = G::Particle.weaponSourceTracersList.begin(); it != G::Particle.weaponSourceTracersList.end(); ++it) {
		// spdlog::info("TracersParticleManager PrecacheParticleSystem Load-> weaponTracer name [{}] ", *it);
		if(FindParticleSystem(it->c_str())) {
			int index = I::BaseClient->PrecacheParticleSystemOffset(it->c_str());
			G::Particle.addLoadedTracerIndex(index);
			G::Particle.addLoadedTracerName(it->c_str());
			// spdlog::debug("TracersParticleManager PrecacheParticleSystem-> weaponTracer name [{}] index[{}] ", *it, index);
		}
	}
	for(auto it = G::Particle.weaponSourceMuzzleList.begin(); it != G::Particle.weaponSourceMuzzleList.end(); ++it) {
		// spdlog::info("TracersParticleManager PrecacheParticleSystem Load-> weaponMuzzle name [{}] ", *it);
		if(FindParticleSystem(it->c_str())) {
			int index = I::BaseClient->PrecacheParticleSystemOffset(it->c_str());
			G::Particle.addLoadedMuzzleIndex(index);
			G::Particle.addLoadedMuzzleName(it->c_str());
			// spdlog::debug("TracersParticleManager PrecacheParticleSystem-> weaponMuzzle name [{}] index[{}] ", *it, index);
		}
	}
	for(auto it = G::Particle.sceneList.begin(); it != G::Particle.sceneList.end(); ++it) {
		// spdlog::info("TracersParticleManager PrecacheParticleSystem Load-> Scene name [{}] ", *it);
		if(FindParticleSystem(it->c_str())) {
			int index = I::BaseClient->PrecacheParticleSystemOffset(it->c_str());
			// spdlog::debug("TracersParticleManager PrecacheParticleSystem-> Scene Particle name [{}] index[{}] ", *it, index);
		}
	}
	for(auto it = G::Particle.damageList.begin(); it != G::Particle.damageList.end(); ++it) {
		const std::string& damage = *it;
		
		for(int i = 0; i < 10 ; i ++) {
			std::string tmpStr = damage + "_" + std::to_string(i);
			if(FindParticleSystem(tmpStr.c_str())) {
				int index = I::BaseClient->PrecacheParticleSystemOffset(tmpStr.c_str());
				// spdlog::debug("TracersParticleManager PrecacheParticleSystem-> Scene Particle name [{}] index[{}] ", tmpStr, index);
			}
			
		}
		// spdlog::info("TracersParticleManager PrecacheParticleSystem Load-> Scene name [{}] ", *it);
		
	}
	G::Particle.Settle();
}


void EngineParticleManager::LoadDefaultModel() {
	for(auto it = G::Particle.modelList.begin(); it != G::Particle.modelList.end(); ++it) {
		int viewModelIndex = I::ModelInfo->GetModelIndex(it->c_str());
		if(viewModelIndex != -1) {
			bool emptyQcTracerFlag = true;
			bool emptyQcMuzzleFlag = true;
			const model_t* model = I::ModelInfo->GetModel(viewModelIndex);
			if(model) {
				const char* kvText = I::ModelInfo->GetModelKeyValueText(model);
				// const char* pModelName = I::ModelInfo->GetModelName(model);
				if(kvText && strcmp(kvText, "") != 0) {
					KeyValues* pKeyVals = G::KeyVals.MNew();
					if(pKeyVals) {
						G::KeyVals.Init(pKeyVals, it->c_str());
						if (G::KeyVals.LoadFromBuffer(pKeyVals, (int)it->c_str(), it->c_str(), kvText, 0 ,0)) {
							const char* tracerTmp = G::KeyVals.GetString(pKeyVals, "necola_tracer", "error");
							if(tracerTmp &&  strcmp(tracerTmp, "error") != 0) {
								if(tracerTmp[0] != '\0') {
									//spdlog::debug("TracersParticleManager LoadDefaultModel-> tracerTmp [{}] ", tracerTmp);
									G::Particle.addSourceQcTracers(viewModelIndex, tracerTmp);
									emptyQcTracerFlag = false;
								}
							}
							const char* muzzleTmp = G::KeyVals.GetString(pKeyVals, "necola_muzzle", "error");
							if(muzzleTmp &&  strcmp(muzzleTmp, "error") != 0 ) {
								if(muzzleTmp[0] != '\0') {
									//spdlog::debug("TracersParticleManager LoadDefaultModel-> muzzleTmp [{}] ", muzzleTmp);
									G::Particle.addSourceQcMuzzle(viewModelIndex, muzzleTmp);
									emptyQcMuzzleFlag = false;
								}
							}
						}
						pKeyVals = nullptr;
						//G::KeyVals.deleteThis(pKeyVals);
					}
				}
			}
			if(emptyQcTracerFlag) {
				G::Particle.addEmptyCustomQcTracerModelIndex(viewModelIndex);
			}
			if(emptyQcMuzzleFlag) {
				G::Particle.addEmptyCustomQcMuzzleModelIndex(viewModelIndex);
			}
		}
		
	}

	
}

void EngineParticleManager::LoadConfig() {
	bool loadTracerInfo = G::Particle.initializeFromJsonFile("necola\\weaponParticles.json");
	if(!loadTracerInfo) {
		spdlog::error("[TracersParticleManager]LevelInitPreEntity->initializeFromJsonFile fail.");
	}
	G::Particle.hasChange = false;
}

void EngineParticleManager::SaveConfig() {
	if(G::Particle.hasChange) {
		G::Particle.exportToFile("necola\\weaponParticles.json");
	}
}

bool EngineParticleManager::CreateCustomParticle(C_BaseAnimating* pAnimating, const char* pName, int iAttachType, int iAttachment) {
	void* particleProperty = GetRetailParticleProperty(pAnimating);
	if(!particleProperty || !pName || !*pName) return false;
	void* pEffect = ParticlePropCreate(particleProperty, pName,
		iAttachType, iAttachment, 0, 0, 0, 0);
	return pEffect!= 0;
}

void EngineParticleManager::StopCustomParticle(C_BaseAnimating* pAnimating, const char* pName) {
	void* particleProperty = GetRetailParticleProperty(pAnimating);
	if(!particleProperty || !pName || !*pName) return;
	ParticlePropStop(particleProperty, pName, false, -1);
}

void EngineParticleManager::CreateFreeParticle(const char* pName, Vector& vector, Vector& qAngle) {
	if(!pName || !*pName) return;
	// spdlog::error("[CreateFreeParticle]pName [{}] ", pName);
	DispatchParticleEffectOffset(pName, (int*)&vector, (int*)&qAngle, 2, 0 ,0 );
}

// void EngineParticleManager::PrecacheParticleSystem(int nStringNumber, const char *pName) {
// 	// spdlog::info("TracersParticleManager PrecacheParticleSystem-> name [{}] index[{}] ", pName, nStringNumber);
// 	return reinterpret_cast<void(__thiscall*)(void*,  int, const char*)>(U::Offsets.m_dwCParticleSystemMgrPrecacheParticleSystem)(I::ParticleSystemMgr, nStringNumber, pName);
// }


int EngineParticleManager::FindParticleSystem(const char* pName) {
	int ret = reinterpret_cast<int(__thiscall*)(void*,  const char*)>(U::Offsets.m_dwCParticleSystemMgrFindParticleSystem)(I::ParticleSystemMgr, pName);
	// spdlog::info("TracersParticleManager FindParticleSystem-> name [{}] index [{}] ", pName, ret);
	return ret;
}

void EngineParticleManager::GetParticleManifest(int* list, const char* filename) {
	reinterpret_cast<void(__cdecl*)(int*, const char*)>(U::Offsets.m_dwGetParticleManifest2)(list, filename);
}

void* EngineParticleManager::ParticlePropCreate(void* pEntity, const char* pszParticleName, int iAttachType, int iAttachmentPoint, int vector1, int vector2, int vector3, int vecOffsetMatrix) {
	if(!pEntity || !pszParticleName
			|| !IsExecutableClientAddress(U::Offsets.m_dwParticlePropCreate)) {
		return nullptr;
	}
	return reinterpret_cast<void*(__thiscall*)(void* , const char*, int, int, int, int, int, int)>(U::Offsets.m_dwParticlePropCreate)(pEntity, pszParticleName, iAttachType, iAttachmentPoint, vector1, vector2, vector3, vecOffsetMatrix);
}


void EngineParticleManager::ParticlePropStop(void* pEntity, const char *pszEffectName, bool bForceRemoveInstantly, int nSplitScreenPlayerSlot) {
	if(!pEntity || !pszEffectName
			|| !IsExecutableClientAddress(U::Offsets.m_dwParticlePropStop)) {
		return;
	}
	return reinterpret_cast<void(__thiscall*)(void* ,const char*, bool, int)>(U::Offsets.m_dwParticlePropStop)(pEntity, pszEffectName, bForceRemoveInstantly, nSplitScreenPlayerSlot);
}

void EngineParticleManager::DispatchParticleEffectOffset(const char* prticleName, int* pVector, int* pQAngle, int attachemntType, int pEntity, int a6) {
	if(!prticleName || !pVector || !pQAngle
			|| !IsExecutableClientAddress(U::Offsets.m_dwDispatchParticleEffect3)) {
		return;
	}
	return reinterpret_cast<void(__cdecl*)(const char*, int*, int*, int, int, int)>(U::Offsets.m_dwDispatchParticleEffect3)(prticleName, pVector, pQAngle, attachemntType, pEntity, a6);
}


std::string& EngineParticleManager::getCurrentScene() {
	return currentScene;
}

void EngineParticleManager::setCurrentScene(const char* particleName) {
	currentScene = std::string(particleName);
}


void EngineParticleManager::StartParticle(int* a1 ) {
 	if(I::EngineClient->IsConnected() && I::EngineClient->IsInGame()) {
 		if(*a1 >= 2) {
			const char* param = (const char *)a1[259];
			if(F::ParticleMgr.FindParticleSystem(param)) {
				C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
				if(pLocal && !pLocal->deadflag()) {
					if (G::Vars.sceneParticlePlayMode == 0) {
						// 默认模式: attach to TerrorPlayer
						F::ParticleMgr.CreateCustomParticle(pLocal->GetBaseAnimating(), param, 1, 0);
					} else {
						// 跳舞模式: attach to ViewModel
						C_BaseViewModel* pViewModel = pLocal->m_hViewModel()->As<C_BaseViewModel*>();
						if(pViewModel) {
							F::ParticleMgr.CreateCustomParticle(pViewModel->GetBaseAnimating(), param, 1, 0);
						}
					}
				}
			}
			
			
		}
 	}
	
}

 void EngineParticleManager::StopParticle( int* a1) {
 	if(I::EngineClient->IsConnected() && I::EngineClient->IsInGame()) {
 		if(*a1 >= 2) {
			const char* param = (const char *)a1[259];
			if(F::ParticleMgr.FindParticleSystem(param)) {
				C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
				if(pLocal && !pLocal->deadflag()) {
					// Stop on both TerrorPlayer and ViewModel to handle mode switch
					F::ParticleMgr.StopCustomParticle(pLocal->GetBaseAnimating(), param);
					C_BaseViewModel* pViewModel = pLocal->m_hViewModel()->As<C_BaseViewModel*>();
					if(pViewModel) {
						F::ParticleMgr.StopCustomParticle(pViewModel->GetBaseAnimating(), param);
					}
				}
			}
			
		}
 	}
	
}
