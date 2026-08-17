#include "MDLCache.h"

#include "../../Vars.h"
#include "../../Feature/ModPolymorphism/ModPolymorphism.h"
#include <regex>
#include <cstring>
#include <spdlog/spdlog.h>
using namespace Hooks;


studiohdr_t* __fastcall MDLCache::GetStudioHdr::Detour(void* pThis, void* edx, MDLHandle_t handle)
{
	studiohdr_t* studioHdrTmp = Func.Original<FN>()(pThis, edx, handle);
	if(G::Vars.enableModelPolymorphism && F::Polymorphism.IsEnabled()) {
		const char* modelname = I::MDLCache->GetModelNameInternalOffset(handle);
		if(modelname) {
			if( strlen(modelname) != 0) {
				if(strstr(modelname, "_ncl") != nullptr) {
					const char* szNameTmp = studioHdrTmp->szName;
					if(strstr(szNameTmp, "_ncl") == nullptr) {
						char insertBuffer[64];
						G::Util.convertNecolaToSzName(modelname, szNameTmp, insertBuffer);
						strcpy(studioHdrTmp->szName,  insertBuffer);
					}
				}
			}
		}
	}
	
	//spdlog::warn("MDLCache::GetStudioHdr::Detour: studioHdrTmp:[{}]", studioHdrTmp->szName);
    return studioHdrTmp;
	
}

FSAsyncStatus_t __stdcall MDLCache::LoadData::Detour(const char* pszFilename,const char* pszPathID, bool bAsync, void* pControl)
{
	if(G::Vars.enableModelPolymorphism && F::Polymorphism.IsEnabled()) {
		std::string changedFileName = G::Util.convertFilenameWithRegex(pszFilename);
		if(changedFileName != pszFilename) {
			//spdlog::warn("MDLCache::LoadData::Detour: pszFilename:[{}] changedFileName:[{}]", pszFilename, changedFileName);
			return Func.Original<FN>()(changedFileName.c_str(), pszPathID, bAsync, pControl);
		}
	}
	
	return Func.Original<FN>()(pszFilename, pszPathID, bAsync, pControl);
}


void MDLCache::Init()
{

	//GetStudioHdr
	{
		using namespace GetStudioHdr;
		const FN pfGetStudioHdr = reinterpret_cast<FN>(U::Offsets.m_dwGetStudioHdr);
		if (pfGetStudioHdr){
			Func.Init(pfGetStudioHdr, &Detour);
		}
	}

	//LoadData
	{
		using namespace LoadData;
		const FN pfLoadData = reinterpret_cast<FN>(U::Offsets.m_dwLoadData);
		if (pfLoadData){
			Func.Init(pfLoadData, &Detour);
		}
	}

}
