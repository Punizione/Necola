#include "HeapSizeHook.h"

#include "../../../sdk/l4d2/interfaces/ICommandLine.h"

#include <spdlog/spdlog.h>
#include <cstdio>
#include <cstring>

// ---------------------------------------------------------------------------
// Tunables
// ---------------------------------------------------------------------------

static constexpr const char* kParmName  = "-heapsize";
static constexpr int        kParmValue = 2097151;   // ~2 GB in KB

// ---------------------------------------------------------------------------
// Detour — vtable[1]  CreateCmdLine(const char*)
// Block command-line rebuild so our -heapsize override is never wiped.
// ---------------------------------------------------------------------------

void __fastcall CHeapSizeHook::CreateCmdLineDetour(
	void* pThis, void* edx, const char* commandline)
{
	spdlog::info("CHeapSizeHook::CreateCmdLineDetour");
	// no-op: launcher.dll calls CreateCmdLine to rebuild the command line
	// from gameinfo.txt basecommandline.  If we let it through, it wipes
	// our -heapsize override.  Just drop the call.
}

// ---------------------------------------------------------------------------
// Init
// ---------------------------------------------------------------------------

void CHeapSizeHook::Init()
{

	HMODULE hTier0 = GetModuleHandleA("tier0.dll");
	if (!hTier0) {
		spdlog::warn("[HeapSizeHook] tier0.dll not loaded");
		return;
	}

	auto pfnCmdLine = reinterpret_cast<void* (*)()>(
		GetProcAddress(hTier0, "CommandLine_Tier0"));
	if (!pfnCmdLine) {
		spdlog::warn("[HeapSizeHook] CommandLine_Tier0 not exported");
		return;
	}

	m_pCmdLine = pfnCmdLine();
	if (!m_pCmdLine) {
		spdlog::warn("[HeapSizeHook] CommandLine_Tier0() returned nullptr");
		return;
	}

	//spdlog::info("[HeapSizeHook] ICommandLine @ 0x{:08X}", reinterpret_cast<uintptr_t>(m_pCmdLine));


	{
		ICommandLine* pCL = static_cast<ICommandLine*>(m_pCmdLine);
		const char* cmm = pCL->GetCmdLine();
		spdlog::info("[HeapSizeHook] CmdLine: {}", cmm);
		pCL->RemoveParm(kParmName);
		pCL->AppendParm(kParmName, "2097151");
	}

	spdlog::info("[HeapSizeHook] set '-heapsize' -> {} KB ({} MB)",
		kParmValue, kParmValue / 1024);

	void** vtable = *reinterpret_cast<void***>(m_pCmdLine);

	{
		m_ppVTableCreateCmdLine = &vtable[1];
		m_pOrigCreateCmdLine = reinterpret_cast<CreateCmdLineFn>(vtable[1]);

		if (!m_pOrigCreateCmdLine) {
			spdlog::warn("[HeapSizeHook] vtable[1] is null");
		} else {
			DWORD old;
			if (VirtualProtect(m_ppVTableCreateCmdLine, sizeof(void*),
					PAGE_READWRITE, &old)) {
				m_dwOldProtect1 = old;
				*m_ppVTableCreateCmdLine = &CreateCmdLineDetour;
				VirtualProtect(m_ppVTableCreateCmdLine, sizeof(void*),
					m_dwOldProtect1, &old);
				m_bHookedCreateCmdLine = true;
				//spdlog::info("[HeapSizeHook] vtable[1] (CreateCmdLine) hooked -> no-op");
			}
		}
	}
}

// ---------------------------------------------------------------------------
// PatchDataCacheSizeLimit
// ---------------------------------------------------------------------------

static constexpr float    kDataCacheMaxOld    = 512.0f;
static constexpr float    kDataCacheMaxNew    = 2048.0f;
static constexpr int      kDataCacheDefault   = 2048;     // MB
static constexpr UINT_PTR kDataCacheMaxRVA    = 0x2A7FC;  // float max limit (global)
static constexpr UINT_PTR kDataCacheConVarRVA = 0x3D858;  // ConVar instance in .data

void CHeapSizeHook::PatchDataCacheSizeLimit()
{
	HMODULE hDC = GetModuleHandleA("datacache.dll");
	if (!hDC) {
		spdlog::info("[HeapSizeHook] datacache.dll not loaded, skip datacachesize patch");
		return;
	}

	UINT_PTR base = reinterpret_cast<UINT_PTR>(hDC);

	// Step 1: patch the hardcoded float max (512 → 2048)
	float* pMax = reinterpret_cast<float*>(base + kDataCacheMaxRVA);
	float current = *pMax;
	//spdlog::info("[HeapSizeHook] datacachesize max: {:.1f} MB", current);

	if (current == kDataCacheMaxNew) {
		spdlog::info("[HeapSizeHook] datacachesize max already {:.1f} MB", kDataCacheMaxNew);
	} else {
		DWORD oldProtect;
		if (VirtualProtect(pMax, sizeof(float), PAGE_READWRITE, &oldProtect)) {
			*pMax = kDataCacheMaxNew;
			VirtualProtect(pMax, sizeof(float), oldProtect, &oldProtect);
			//spdlog::info("[HeapSizeHook] datacachesize max: {:.1f} -> {:.1f} MB",kDataCacheMaxOld, kDataCacheMaxNew);
		}
	}

	// Step 2: directly set ConVar to 2048 so it doesn't start at 64.
	// ConVar layout verified from base constructor @ 0x10019500:
	//   +0x2C  m_fValue      (float)
	//   +0x30  m_nValue      (int)
	//   +0x40  m_fMaxVal     (float) — per-instance upper bound
	//   +0x44  m_fnChangeCallback
	UINT_PTR pConVar = base + kDataCacheConVarRVA;
	float*   pfVal   = reinterpret_cast<float*>(pConVar + 0x2C);
	int*     pnVal   = reinterpret_cast<int*>(pConVar + 0x30);
	float*   pfMax   = reinterpret_cast<float*>(pConVar + 0x40);
	UINT_PTR* ppCB   = reinterpret_cast<UINT_PTR*>(pConVar + 0x44);

	int   oldInt   = *pnVal;
	float oldFloat = *pfVal;

	if (oldInt == kDataCacheDefault) {
		spdlog::info("[HeapSizeHook] datacachesize already {} MB", kDataCacheDefault);
		return;
	}

	*pfMax = kDataCacheMaxNew;
	*pnVal = kDataCacheDefault;
	*pfVal = static_cast<float>(kDataCacheDefault);

	// DataCacheSize_f(IConVar*, const char*, float) — FREE function, __cdecl.
	// Confirmed by Source 2013 source + disasm: pConVar from [ebp+8] (not ecx).
	using CvCallback = void(__cdecl*)(void* pVar, const char* pOldValue, float flOldValue);
	CvCallback pCB = reinterpret_cast<CvCallback>(*ppCB);
	if (pCB) {
		char oldStr[16];
		snprintf(oldStr, sizeof(oldStr), "%d", oldInt);
		pCB(reinterpret_cast<void*>(pConVar), oldStr, oldFloat);
		// spdlog::info("[HeapSizeHook] datacachesize: {} MB -> {} MB", oldInt, kDataCacheDefault);
	}
}

// ---------------------------------------------------------------------------
// Undo
// ---------------------------------------------------------------------------

void CHeapSizeHook::Undo()
{
	if (m_bHookedCreateCmdLine && m_ppVTableCreateCmdLine && m_pOrigCreateCmdLine) {
		DWORD dummy;
		VirtualProtect(m_ppVTableCreateCmdLine, sizeof(void*), PAGE_READWRITE, &dummy);
		*m_ppVTableCreateCmdLine = reinterpret_cast<void*>(m_pOrigCreateCmdLine);
		VirtualProtect(m_ppVTableCreateCmdLine, sizeof(void*), m_dwOldProtect1, &dummy);
		//spdlog::info("[HeapSizeHook] vtable[1] restored");
	}

	m_bHookedCreateCmdLine = false;
	m_pCmdLine              = nullptr;
	m_pOrigCreateCmdLine    = nullptr;
	m_ppVTableCreateCmdLine = nullptr;
}
