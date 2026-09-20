#include "MDLCache.h"

#include "../../Vars.h"
#include "../../Feature/ModPolymorphism/ModPolymorphism.h"
#include "../../Feature/ModPolymorphism/MdlRuntimeBridge.h"
#include <cstring>
using namespace Hooks;

namespace {
	bool IsReadStudioHdrTargetValid(DWORD address) {
		const HMODULE module = GetModuleHandleA("datacache.dll");
		if(!module || !address) return false;
		MEMORY_BASIC_INFORMATION memory = {};
		if(!VirtualQuery(reinterpret_cast<const void*>(address), &memory, sizeof(memory))
				|| memory.State != MEM_COMMIT || memory.AllocationBase != module
				|| (memory.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0) return false;
		const DWORD protection = memory.Protect & 0xFF;
		return protection == PAGE_EXECUTE || protection == PAGE_EXECUTE_READ
			|| protection == PAGE_EXECUTE_READWRITE || protection == PAGE_EXECUTE_WRITECOPY;
	}

}

bool __fastcall MDLCache::ReadStudioHdr::Detour(void* pThis, void* edx,
		MDLHandle_t handle, const char* modelPath, void* utlBuffer)
{
	const bool valid = Func.Original<FN>()(pThis, edx, handle, modelPath, utlBuffer);
	F::MdlRuntime.RecordHeaderResult(modelPath, handle, valid);
	return valid;
}

studiohdr_t* __fastcall MDLCache::GetStudioHdr::Detour(void* pThis, void* edx, MDLHandle_t handle)
{
	studiohdr_t* studioHdrTmp = Func.Original<FN>()(pThis, edx, handle);
	if(G::Vars.enableModelPolymorphism && F::Polymorphism.IsEnabled()) {
		const char* modelname = I::MDLCache->GetModelNameInternalOffset(handle);
		if(modelname) {
			if( strlen(modelname) != 0) {
				if(strstr(modelname, "_ncl") != nullptr) {
					if(!studioHdrTmp) {
						return nullptr;
					}
					const char* szNameTmp = studioHdrTmp->szName;
					if(strcmp(szNameTmp, "error.mdl") == 0) {
						return studioHdrTmp;
					}
					if(strstr(szNameTmp, "_ncl") == nullptr) {
						char insertBuffer[64];
						G::Util.convertNecolaToSzName(modelname, szNameTmp, insertBuffer);
						strcpy(studioHdrTmp->szName,  insertBuffer);
					}
				}
			}
		}
	}
	
    return studioHdrTmp;
	
}

FSAsyncStatus_t __stdcall MDLCache::LoadData::Detour(const char* pszFilename,const char* pszPathID, bool bAsync, void* pControl)
{
	const char* resolvedFilename = pszFilename;
	std::string changedFileName;
	if(G::Vars.enableModelPolymorphism && F::Polymorphism.IsEnabled()) {
		changedFileName = G::Util.convertFilenameWithRegex(pszFilename);
		if(pszFilename && changedFileName != pszFilename) {
			resolvedFilename = changedFileName.c_str();
		}
	}

	return Func.Original<FN>()(resolvedFilename, pszPathID, bAsync, pControl);
}


void MDLCache::Init()
{
	if(MdlRuntimeBridge::Enabled) {
		F::MdlRuntime.SetHeaderObserverReady(false);
		using namespace ReadStudioHdr;
		const DWORD target = U::Offsets.m_dwReadStudioHdr;
		if(IsReadStudioHdrTargetValid(target)
				&& Func.Init(reinterpret_cast<FN>(target), &Detour)) {
			const MH_STATUS status = MH_EnableHook(reinterpret_cast<void*>(target));
			const bool ready = status == MH_OK || status == MH_ERROR_ENABLED;
			F::MdlRuntime.SetHeaderObserverReady(ready);
			if(!ready) {
				MH_RemoveHook(reinterpret_cast<void*>(target));
			}
		}
	}

	//GetStudioHdr
	{
		using namespace GetStudioHdr;
		const FN pfGetStudioHdr = reinterpret_cast<FN>(U::Offsets.m_dwGetStudioHdr);
		if (pfGetStudioHdr) Func.Init(pfGetStudioHdr, &Detour);
	}

	//LoadData
	{
		using namespace LoadData;
		const FN pfLoadData = reinterpret_cast<FN>(U::Offsets.m_dwLoadData);
		if (pfLoadData) Func.Init(pfLoadData, &Detour);
	}

}
