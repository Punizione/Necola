#pragma once

#include <Windows.h>

// HeapSizeHook: override -heapsize to 2 GB and patch datacachesize max to 2048 MB.


class CHeapSizeHook
{
public:
	void Init();
	void Undo();


	void PatchDataCacheSizeLimit();

private:
	// vtable[1]: void CreateCmdLine(const char*) — launcher.dll rebuild
	using CreateCmdLineFn = void(__fastcall*)(void* pThis, void* edx,
		const char* commandline);

	static void __fastcall CreateCmdLineDetour(void* pThis, void* edx,
		const char* commandline);

	void*    m_pCmdLine            = nullptr;
	CreateCmdLineFn m_pOrigCreateCmdLine = nullptr;
	void**   m_ppVTableCreateCmdLine = nullptr;
	DWORD    m_dwOldProtect1       = 0;
	bool     m_bHookedCreateCmdLine = false;
};

namespace F { inline CHeapSizeHook HeapSizeHook; }
