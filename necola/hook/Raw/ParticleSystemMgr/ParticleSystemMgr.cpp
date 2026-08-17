#include "ParticleSystemMgr.h"
#include <spdlog/spdlog.h>
#include <cstdio>

#include "../../Feature/WeaponParticleModify/EngineParticleManager.h"


using namespace Hooks;

void __fastcall ParticleSystemMgr::PrecacheParticleSystem::Detour(void* pThis, void* edx, int nIndex, const char* pParticleSystemName)
{
	spdlog::info("ParticleSystemMgr PrecacheParticleSystem->nIndex [{}] pParticleSystemName[{}]", nIndex, pParticleSystemName);	
	Func.Original<FN>()(pThis, edx, nIndex, pParticleSystemName);
}

int __fastcall ParticleSystemMgr::FindPrecachedParticleSystem::Detour(void* pThis, void* edx, int nPrecacheIndex)
{
	int dmfPtr = Func.Original<FN>()(pThis, edx, nPrecacheIndex);
	spdlog::info("ParticleSystemMgr FindPrecachedParticleSystem->nPrecacheIndex [{}] dmfPtr[{}]", nPrecacheIndex, dmfPtr);
	return dmfPtr;
}

void __cdecl ParticleSystemMgr::GetParticleManifest::Detour(int* list)
{
	Func.Original<FN>()(list);
	// spdlog::info("ParticleSystemMgr GetParticleManifest");

	if(G::Vars.customParticleManifest) {
		// spdlog::info("=============Custom Particle Manifest Load Start==============");
		FileFindHandle_t findHandle;
		const char* pFilename = I::FileSystem->FindFirst("particles/necola_*.txt", &findHandle);
		while (pFilename)
		{
			char fullPath[256];
			snprintf(fullPath, sizeof(fullPath), "particles/%s", pFilename);
			F::ParticleMgr.GetParticleManifest(list, fullPath);
			// spdlog::info("ParticleSystemMgr Load Custom Particle Manifest:[{}]", pFilename);

			pFilename = I::FileSystem->FindNext(findHandle);
		}
		I::FileSystem->FindClose(findHandle);
		// spdlog::info("=============Custom Particle Manifest Load End==============");
	}
	// return dmfPtr;
}


void ParticleSystemMgr::Init()
{
	// {
	// 	using namespace PrecacheParticleSystem;
	// 	const FN pfCParticleSystemMgrPrecacheParticleSystem = reinterpret_cast<FN>(U::Offsets.m_dwCParticleSystemMgrPrecacheParticleSystem);
	// 	if( pfCParticleSystemMgrPrecacheParticleSystem ) {
	// 		//Func.Init(pfCParticleSystemMgrPrecacheParticleSystem, &Detour);
	// 	}
	// }

	// {
	// 	using namespace FindPrecachedParticleSystem;
	// 	const FN pfCParticleSystemMgrFindPrecachedParticleSystem = reinterpret_cast<FN>(U::Offsets.m_dwCParticleSystemMgrFindPrecachedParticleSystem);
	// 	if( pfCParticleSystemMgrFindPrecachedParticleSystem ) {
	// 		//Func.Init(pfCParticleSystemMgrFindPrecachedParticleSystem, &Detour);
	// 	}
	// }

	{
		using namespace GetParticleManifest;
		const FN pfGetParticleManifest = reinterpret_cast<FN>(U::Offsets.m_dwGetParticleManifest);
		if( pfGetParticleManifest ) {
			Func.Init(pfGetParticleManifest, &Detour);
		}
	}

}
