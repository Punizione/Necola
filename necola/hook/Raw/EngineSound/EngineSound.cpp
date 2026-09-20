#include "EngineSound.h"

#include "../../Vars.h"
#include "../../Feature/ModPolymorphism/ModPolymorphism.h"
#include "../../Feature/WeaponParticleModify/EngineParticleManager.h"
#include <spdlog/spdlog.h>

using namespace Hooks;


void __fastcall EngineSound::EmitSoundSTD::Detour(
	IEngineSound* ecx, void* edx,
	IRecipientFilter& filter, int iEntIndex, int iChannel, const char* pSample,
	float flVolume, SoundLevel_t iSoundLevel, int iFlags, int iPitch,
	const Vector* pOrigin, const Vector* pDirection,
	CUtlVector<Vector>* pUtlVecOrigins, bool bUpdatePositions,
	float soundtime, int speakerentity)
{
	(void)edx;

	
	//spdlog::info("[SoundPolymorphism]EngineSound->pSample:[{}], weaponID:[{}]", pSample, weaponID);
	
	if(G::Vars.enableModelPolymorphism && F::Polymorphism.IsEnabled() && iEntIndex > 0) {
		if(I::EngineClient->IsConnected() && I::EngineClient->IsInGame()) {
			C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
			if(pLocal && !pLocal->deadflag()) {
				C_BaseViewModel* pViewModel = pLocal->m_hViewModel()->As<C_BaseViewModel*>();
				bool flag = false;
				if(iEntIndex == pLocal->entindex()) {
					flag = true;
				}
				if(!flag) {
					if(pViewModel && iEntIndex == pViewModel->entindex()) {
						flag = true;
					}
				}
				if(flag) {
					int weaponID = G::WeaponSound.findMatchingWeaponId(pSample);
					if(weaponID != -1) {
						C_TerrorWeapon* pWeapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
						if(pWeapon && G::WeaponPoly.containsEntity(pWeapon->entindex())) {
							int activeWeaponID = pWeapon->GetWeaponID();
							if(activeWeaponID == NECOLA_WEAPON_MELEE) {
								activeWeaponID = G::Util.getWeaponIDWithSubtype(I::ModelInfo->GetModelName(pWeapon->GetModel()));
							}
							if(activeWeaponID == weaponID) {
								int poly = G::WeaponPoly.getPolyByEntityID(pWeapon->entindex());
								int soundIdx = G::WeaponSound.findMatchingSourceSoundIndex(weaponID, pSample);
								if(soundIdx >= 0) {
									std::string polySound = G::WeaponSound.getPolySoundName(weaponID, soundIdx, poly);
									if(!polySound.empty()) {
										// polySound.c_str()
										//spdlog::info("[SoundPolymorphism]EngineSound->EmitSoundSTD->entIndex:[{}], source:[{}], poly:[{}]", iEntIndex, pSample, polySound);
										return Table.Original<FN>(Index)(ecx, filter, iEntIndex, iChannel,
											polySound.c_str(), flVolume, iSoundLevel, iFlags, iPitch,
											pOrigin, pDirection, pUtlVecOrigins, bUpdatePositions,
											soundtime, speakerentity);
										
									}
								}
							}
						}
					}
					
				}
			}
		}
	}
	
	if(iFlags == 4) {
		if(I::EngineClient->IsConnected() && I::EngineClient->IsInGame()) {
			C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
			if(pLocal && !pLocal->deadflag()) {
				C_BaseViewModel* pViewModel = pLocal->m_hViewModel()->As<C_BaseViewModel*>();
				if(pViewModel && pViewModel->entindex() == iEntIndex) {
					Table.Original<FN>(Index)(ecx, filter, pLocal->entindex(), iChannel,
						pSample, flVolume, iSoundLevel, iFlags, iPitch,
						pOrigin, pDirection, pUtlVecOrigins, bUpdatePositions,
						soundtime, speakerentity);
					// return;
				}
			}
		}
	}
	// spdlog::info("[SoundPolymorphism]EngineSound->EmitSoundSTD->entIndex:[{}], source:[{}], iChannel:[{}] iFlags:[{}]", iEntIndex, pSample, iChannel, iFlags);
	Table.Original<FN>(Index)(ecx, filter, iEntIndex, iChannel, pSample,
		flVolume, iSoundLevel, iFlags, iPitch, pOrigin, pDirection,
		pUtlVecOrigins, bUpdatePositions, soundtime, speakerentity);

}





void EngineSound::Init()
{
	Table.Init(I::EngineSound);
	Table.Hook(&EmitSoundSTD::Detour, EmitSoundSTD::Index);
}
