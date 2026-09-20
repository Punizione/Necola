#include "BaseClient.h"
#include "../../Feature/InspectInitiative/InspectInitiative.h"
#include "../../Feature/ModPolymorphism/ModPolymorphism.h"
#include "../../Feature/WeaponParticleModify/EngineParticleManager.h"
#include "../../Feature/MenuManager/MenuManager.h"
#include "../../Feature/KillStatistics/KillStatistics.h"
#include "../BaseEntity/BaseEntity.h"
#include "../../../sdk/utils/FeatureConfigManager.h"
#include "../../Feature/AdsSupport/AdsSupport.h"
#include "../../Feature/AdsSupport/EmptyReloadController.h"
#include "../../Feature/AdsSupport/AdsScopeRenderTarget.h"
#include "../../Feature/ViewModelAddon/ViewModelAddonManager.h"
#include "../../Feature/ViewModelAddon/ViewModelAddonEditor.h"
#include "../../Feature/ViewModelCamera/ViewModelCameraController.h"
#include "../../Feature/SequenceModify/SequenceModify.h"
#include "../../Feature/BodygroupFix/BodygroupFix.h"

#include <spdlog/spdlog.h>
#include <Windows.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>


using namespace Hooks;

namespace
{
	constexpr unsigned int ClientRenderViewIndex = 26u;
	constexpr unsigned int ViewRenderRenderViewIndex = 6u;
	constexpr unsigned int RenderViewPush3DViewIndex = 41u;
	constexpr unsigned int RenderViewPopViewIndex = 43u;
	constexpr std::size_t ClientRenderViewWrapperLength = 33u;
	constexpr std::size_t ViewRenderStorageOperandOffset = 8u;
	constexpr std::size_t ViewDrawSceneCallOffset = 0x594u;
	constexpr std::size_t ScopeFrustumStorageSize = 6u * 20u;
	constexpr int ViewIdMain = 0;
	constexpr int ViewIdMonitor = 2;
	constexpr int Skybox2DVisible = 2;
	constexpr std::uint32_t RetailEngineTimestamp = 0x6A440ED6u;
	constexpr std::uint32_t RetailEngineImageSize = 0x0073F000u;
	constexpr std::uint32_t RetailEngineChecksum = 0x0049EF40u;
	constexpr std::uint8_t ClientRenderViewPrefix[] = {
		0x55, 0x8B, 0xEC, 0x8B, 0x45, 0x10, 0x8B, 0x0D
	};
	constexpr std::uint8_t ClientRenderViewSuffix[] = {
		0x8B, 0x11, 0x8B, 0x52, 0x18, 0x50, 0x8B, 0x45,
		0x0C, 0x50, 0x8B, 0x45, 0x08, 0x50, 0x50, 0xFF,
		0xD2, 0x5D, 0xC2, 0x0C, 0x00
	};
	static_assert(sizeof(ClientRenderViewPrefix) + sizeof(std::uint32_t)
		+ sizeof(ClientRenderViewSuffix) == ClientRenderViewWrapperLength,
		"VClient016::RenderView wrapper shape must cover the complete function");
	constexpr std::uint8_t ViewDrawScenePrefix[] = {
		0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x1C, 0xA1
	};
	constexpr std::uint8_t ViewDrawSceneCallPrefix[] = {
		0x51, 0x8B, 0x4D, 0xA4, 0x52, 0x8B, 0x55, 0xA8,
		0x6A, 0x00, 0x50, 0x57, 0x51, 0x52, 0x8B, 0xCB
	};

	using Push3DViewFn = void(__thiscall*)(void*, const CViewSetup*, int,
		ITexture*, void*);
	using PopViewFn = void(__thiscall*)(void*, void*);

	Push3DViewFn g_push3DView = nullptr;
	PopViewFn g_popView = nullptr;

	bool IsReadableRange(const void* address, std::size_t size)
	{
		if (!address || size == 0u)
			return false;

		MEMORY_BASIC_INFORMATION memory = {};
		if (!VirtualQuery(address, &memory, sizeof(memory))
			|| memory.State != MEM_COMMIT
			|| (memory.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0) {
			return false;
		}

		switch (memory.Protect & 0xFFu)
		{
			case PAGE_READONLY:
			case PAGE_READWRITE:
			case PAGE_WRITECOPY:
			case PAGE_EXECUTE_READ:
			case PAGE_EXECUTE_READWRITE:
			case PAGE_EXECUTE_WRITECOPY:
				break;
			default:
				return false;
		}

		const auto begin = reinterpret_cast<std::uintptr_t>(address);
		const auto end = begin + size;
		const auto regionEnd = reinterpret_cast<std::uintptr_t>(memory.BaseAddress)
			+ memory.RegionSize;
		return end >= begin && end <= regionEnd;
	}

	bool IsExecutableAddress(const void* address)
	{
		MEMORY_BASIC_INFORMATION memory = {};
		if (!address || !VirtualQuery(address, &memory, sizeof(memory))
			|| memory.State != MEM_COMMIT
			|| (memory.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0) {
			return false;
		}

		switch (memory.Protect & 0xFFu)
		{
			case PAGE_EXECUTE:
			case PAGE_EXECUTE_READ:
			case PAGE_EXECUTE_READWRITE:
			case PAGE_EXECUTE_WRITECOPY:
				return true;
			default:
				return false;
		}
	}

	bool IsRangeInModule(HMODULE module, const void* address, std::size_t size)
	{
		if (!module || !address || size == 0u
			|| !IsReadableRange(module, sizeof(IMAGE_DOS_HEADER))) {
			return false;
		}

		const auto base = reinterpret_cast<std::uintptr_t>(module);
		const auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(module);
		if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0)
			return false;

		const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(
			base + static_cast<std::uintptr_t>(dos->e_lfanew));
		if (!IsReadableRange(nt, sizeof(*nt)) || nt->Signature != IMAGE_NT_SIGNATURE)
			return false;

		const auto begin = reinterpret_cast<std::uintptr_t>(address);
		const auto end = begin + size;
		const auto moduleEnd = base + nt->OptionalHeader.SizeOfImage;
		return end >= begin && begin >= base && end <= moduleEnd;
	}

	bool IsExpectedRetailEngine(HMODULE module)
	{
		if (!module || !IsReadableRange(module, sizeof(IMAGE_DOS_HEADER)))
			return false;

		const auto base = reinterpret_cast<std::uintptr_t>(module);
		const auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(module);
		if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0)
			return false;

		const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(
			base + static_cast<std::uintptr_t>(dos->e_lfanew));
		return IsReadableRange(nt, sizeof(*nt))
			&& nt->Signature == IMAGE_NT_SIGNATURE
			&& nt->FileHeader.TimeDateStamp == RetailEngineTimestamp
			&& nt->OptionalHeader.SizeOfImage == RetailEngineImageSize
			&& nt->OptionalHeader.CheckSum == RetailEngineChecksum;
	}

	void* ResolveViewRenderRenderView()
	{
		if (!I::BaseClient || !IsReadableRange(I::BaseClient, sizeof(void*)))
			return nullptr;

		auto clientTable = *reinterpret_cast<void***>(I::BaseClient);
		if (!IsReadableRange(clientTable,
				(ClientRenderViewIndex + 1u) * sizeof(void*))) {
			return nullptr;
		}

		const auto wrapper = reinterpret_cast<const std::uint8_t*>(
			clientTable[ClientRenderViewIndex]);
		if (!IsReadableRange(wrapper, ClientRenderViewWrapperLength)
			|| !IsExecutableAddress(wrapper)) {
			return nullptr;
		}

		// L4D2's VClient016::RenderView wrapper loads the global CViewRender
		// pointer and forwards exactly four stack parameters to virtual slot 6.
		// Validate the complete wrapper shape (except its absolute pointer
		// operand) before accepting that ABI. Any changed client build fails
		// closed instead of calling a guessed signature.
		if (std::memcmp(wrapper, ClientRenderViewPrefix,
				sizeof(ClientRenderViewPrefix)) != 0
			|| std::memcmp(wrapper + ViewRenderStorageOperandOffset
					+ sizeof(std::uint32_t), ClientRenderViewSuffix,
					sizeof(ClientRenderViewSuffix)) != 0) {
			return nullptr;
		}

		const auto storageAddress = static_cast<std::uintptr_t>(
			*reinterpret_cast<const std::uint32_t*>(
				wrapper + ViewRenderStorageOperandOffset));
		const auto storage = reinterpret_cast<void* const*>(storageAddress);
		if (!IsReadableRange(storage, sizeof(void*)))
			return nullptr;

		void* viewRender = *storage;
		if (!IsReadableRange(viewRender, sizeof(void*)))
			return nullptr;

		auto viewRenderTable = *reinterpret_cast<void***>(viewRender);
		if (!IsReadableRange(viewRenderTable,
				(ViewRenderRenderViewIndex + 1u) * sizeof(void*))) {
			return nullptr;
		}

		void* target = viewRenderTable[ViewRenderRenderViewIndex];
		return IsExecutableAddress(target) ? target : nullptr;
	}

	void* ResolveViewDrawScene()
	{
		const auto renderView = reinterpret_cast<const std::uint8_t*>(
			ResolveViewRenderRenderView());
		HMODULE clientModule = GetModuleHandleA("client.dll");
		if (!renderView || !IsRangeInModule(clientModule, renderView,
				ViewDrawSceneCallOffset + 5u)) {
			return nullptr;
		}

		// Current retail CViewRender::RenderView calls ViewDrawScene at +0x594.
		// Resolve the relative call instead of embedding an ASLR-sensitive
		// address, then validate the target's module and prologue. A changed game
		// build disables the scope pass rather than calling a guessed ABI.
		const auto call = renderView + ViewDrawSceneCallOffset;
		if (call[0] != 0xE8u
			|| std::memcmp(call - sizeof(ViewDrawSceneCallPrefix),
				ViewDrawSceneCallPrefix,
				sizeof(ViewDrawSceneCallPrefix)) != 0) {
			return nullptr;
		}

		std::int32_t displacement = 0;
		std::memcpy(&displacement, call + 1u, sizeof(displacement));
		const auto target = call + 5u + displacement;
		if (!IsRangeInModule(clientModule, target, sizeof(ViewDrawScenePrefix))
			|| !IsExecutableAddress(target)
			|| std::memcmp(target, ViewDrawScenePrefix,
				sizeof(ViewDrawScenePrefix)) != 0) {
			return nullptr;
		}
		return const_cast<std::uint8_t*>(target);
	}

	bool ResolveMonitorViewStack()
	{
		g_push3DView = nullptr;
		g_popView = nullptr;
		if (!I::RenderView || !IsReadableRange(I::RenderView, sizeof(void*)))
			return false;

		auto table = *reinterpret_cast<void***>(I::RenderView);
		if (!IsReadableRange(table,
				(RenderViewPopViewIndex + 1u) * sizeof(void*))) {
			return false;
		}

		void* pushTarget = table[RenderViewPush3DViewIndex];
		void* popTarget = table[RenderViewPopViewIndex];
		HMODULE engineModule = GetModuleHandleA("engine.dll");
		// Slot 41/43 signatures are private ABI. Bind them to the exact retail
		// engine image used to recover those signatures; a later image with the
		// same interface name must fail closed until its call sites are audited.
		if (!IsExpectedRetailEngine(engineModule)
			|| !IsRangeInModule(engineModule, pushTarget, 1u)
			|| !IsRangeInModule(engineModule, popTarget, 1u)
			|| !IsExecutableAddress(pushTarget)
			|| !IsExecutableAddress(popTarget)) {
			return false;
		}

		g_push3DView = reinterpret_cast<Push3DViewFn>(pushTarget);
		g_popView = reinterpret_cast<PopViewFn>(popTarget);
		return true;
	}
}

void __fastcall BaseClient::LevelInitPreEntity::Detour(void* ecx, void* edx, char const* pMapName)
{
	//std::cout << "LevelInitPreEntity" << std::endl;
	F::Polymorphism.ResetEnableState();
	F::AdsScopeRT.OnLevelInit();
	F::AdsMgr.OnLevelInit();
	F::ViewModelAddonMgr.OnLevelInit();
	F::ViewModelCameraMgr.OnLevelInit();
	if(G::Vars.openInspect) {
		F::Inspect.clearAmmoStore();
	}
	

	// Reset SequenceModify per-map state to prevent stale sequence/weapon
	// state from the previous map leaking into the new map. Without this,
	// weapon-change detection can fail when entity indices match across
	// map transitions, causing invalid sequences to be applied to the new
	// map's model variants.
	if (G::Vars.animSequenceModify) {
		F::SModify.init();
	}
	
	{
		F::MenuMgr.InitMenuFonts();
	}
	// Merge all FeatureConfig.json reads/writes into a single file access.
	{
		nlohmann::json doc = NecolaConfig::LoadConfig();
		bool needsWrite = false;

		// KillStatistics persistent mode: merge total into doc, then reload base.
		if (G::Vars.openKillStatistics && F::KSCounter.killCountMode == KS_MODE_PERSISTENT) {
			F::KSCounter.onLevelInitPreEntityWithDoc(doc);
			needsWrite = true;
		}

		if (needsWrite) {
			NecolaConfig::SaveConfig(doc);
		}
	}
	{
		F::MenuMgr.InitMenuFonts();
	}
	
	if(G::Vars.shootingParticlesFXChange) {

		F::ParticleMgr.SaveConfig();
		F::ParticleMgr.clear();
		F::MenuMgr.clearDefaultMenuOptions();
		F::MenuMgr.LoadConfigOptions();
		F::MenuMgr.InitParticleMenuOptions();

		F::ParticleMgr.LoadDefaultModel();
		
		F::ParticleMgr.LoadConfig();
		F::ParticleMgr.PrecacheParticle();
	}
	
	// Note: Entity hooks are now handled in real-time by EngineVGui::Paint
	// No need to reinitialize hooks here as Paint continuously updates entity hooks
	
	// if(G::Vars.customParticleManifest) {
		
	// }
	Table.Original<FN>(Index)(ecx, edx, pMapName);
	
}

void __fastcall BaseClient::LevelInitPostEntity::Detour(void* ecx, void* edx)
{
	
	Table.Original<FN>(Index)(ecx, edx);
	if(F::ParticleMgr.getMapTranstion()) {
		std::string& currentScene = F::ParticleMgr.getCurrentScene();
		if(!currentScene.empty()) {
			std::string combinedS = "ncl_particle_start " + currentScene;
			// F::ParticleMgr.setCurrentScene(option.particle.c_str());
			I::EngineClient->ClientCmd(combinedS.c_str());
		}
		F::ParticleMgr.setMapTranstion(false);
	}
	if(G::Vars.enableModelPolymorphism) {
		F::Polymorphism.UpdateEnableState();
		F::Polymorphism.ApplyPendingPolyMode();
		F::Polymorphism.clear();
		if (F::Polymorphism.IsEnabled()) {
			F::Polymorphism.PrecacheNecolaSound();
			F::Polymorphism.LoadModel();
			if(G::Vars.enableModelPolymorphism) {
				F::Polymorphism.PrecacheSound();
			}
		}
	}
	if(G::Vars.shootingParticlesFXChange) {
		F::Polymorphism.RegisterNclQcParticles();
	}
	if (G::Vars.enableModelPolymorphism && F::Polymorphism.IsEnabled()) {
		// One-shot recovery by design: run once at the end of level init and do
		// not retry based on whether the local weapon is available yet.
		F::Polymorphism.CheckLocalWeaponNoDefaultOnce();
	}
}

void __fastcall BaseClient::LevelShutdown::Detour(void* ecx, void* edx)
{
	F::AdsMgr.OnLevelShutdown();
	F::AdsScopeRT.OnLevelShutdown();
	F::ViewModelAddonEditorMgr.OnLevelShutdown();
	F::ViewModelAddonMgr.OnLevelShutdown();
	F::ViewModelCameraMgr.OnLevelShutdown();
	Table.Original<FN>(Index)(ecx, edx);
	if(G::Vars.openInspect) {
		F::Inspect.clearAmmoStore();
	}
	if(G::Vars.enableModelPolymorphism) {
		F::Polymorphism.clearModel();
		F::Polymorphism.clear();
	}
}

bool BaseClient::ViewDrawScene::Init()
{
	if (!ResolveMonitorViewStack()) {
		if(G::Vars.adsScopeLog)
			spdlog::error("[ADS Scope] Failed to validate VEngineRenderView013 Push3DView/PopView; scope pass disabled");
		return false;
	}

	void* target = ResolveViewDrawScene();
	if (!target) {
		g_push3DView = nullptr;
		g_popView = nullptr;
		if(G::Vars.adsScopeLog)
			spdlog::error("[ADS Scope] Failed to resolve retail CViewRender::ViewDrawScene; scope pass disabled");
		return false;
	}

	if (!Func.Init(target, &Detour)) {
		g_push3DView = nullptr;
		g_popView = nullptr;
		if(G::Vars.adsScopeLog)
			spdlog::error("[ADS Scope] Failed to hook CViewRender::ViewDrawScene; scope pass disabled");
		return false;
	}

	if(G::Vars.adsScopeLog)
		spdlog::info("[ADS Scope] Monitor-style CViewRender::ViewDrawScene hook installed");
	return true;
}

void __fastcall BaseClient::ViewDrawScene::Detour(void* ecx, void* edx,
	bool drew3dSkybox, int skyboxVisible, const CViewSetup* view,
	int clearFlags, int viewId, void* visibleFogVolumeInfo,
	const void* waterRenderInfo, bool drawViewModel,
	int baseDrawFlags, void* customVisibility)
{
	static thread_local bool renderingScopePass = false;
	auto original = Func.Original<FN>();
	// Enter only from the already-initialized primary scene layer. The nested
	// call uses the original trampoline with VIEW_MONITOR, so it cannot re-enter
	// this detour or recurse through the full RenderView state machine.
	if (!renderingScopePass && view && viewId == ViewIdMain
		&& g_push3DView && g_popView && I::RenderView) {
		CViewSetup scopeView = {};
		ITexture* renderTarget = nullptr;
		if (F::AdsScopeRT.BeginScopePass(*view, F::AdsMgr.IsAdsActive(),
				scopeView, renderTarget)) {
			alignas(16) std::array<std::uint8_t, ScopeFrustumStorageSize> scopeFrustum = {};
			renderingScopePass = true;
			g_push3DView(I::RenderView, &scopeView,
				VIEW_CLEAR_COLOR | VIEW_CLEAR_DEPTH,
				renderTarget, scopeFrustum.data());
			original(ecx, edx, false, Skybox2DVisible, &scopeView,
				0, ViewIdMonitor, visibleFogVolumeInfo, waterRenderInfo,
				false, 0, nullptr);
			g_popView(I::RenderView, scopeFrustum.data());
			F::AdsScopeRT.EndScopePass();
			renderingScopePass = false;
		}
	}

	original(ecx, edx, drew3dSkybox, skyboxVisible, view, clearFlags,
		viewId, visibleFogVolumeInfo, waterRenderInfo, drawViewModel,
		baseDrawFlags, customVisibility);
}




void __fastcall BaseClient::FrameStageNotify::Detour(void* ecx, void* edx, ClientFrameStage_t curStage)
{
	switch(curStage)
	{
		case FRAME_RENDER_START:
		{
			
			if(G::Vars.enableModelPolymorphism && F::Polymorphism.IsEnabled()){
				F::Polymorphism.ModifyEntityPolyPerFrame();
				F::Polymorphism.ModifyLocalPlayerViewModel();
			}

			// ADS: FRAME_RENDER_START在渲染前最后执行，用于检测武器变更/切换并触发SilentExitADS。
			// 序列设置由SetSequence::Detour和RecvProxySequenceViewModel::Detour负责。
			if (G::Vars.enableAdsSupport) {
				F::AdsMgr.FrameUpdate();
			}

			// Bodygroup fix: always-on, re-applies cached bodygroup values every frame
			// to work around the L4D2 engine bug where AE_CL_BODYGROUP_SET_VALUE doesn't function.
			F::BodygroupFix.FrameUpdate();
			break;
			
		}
		default: break;
	}
	Table.Original<FN>(Index)(ecx, edx, curStage);
	
	switch(curStage)
	{
		case FRAME_NET_UPDATE_END:
		//case FRAME_NET_UPDATE_POSTDATAUPDATE_END:
		{
			if(G::Vars.openInspect) {
				F::Inspect.updateAmmoStore();
			}
			if(G::Vars.enableModelPolymorphism && F::Polymorphism.IsEnabled()){
				F::Polymorphism.ModifyEntityPolyPerFrame();
				F::Polymorphism.ModifyLocalPlayerViewModel();
			}

			if (G::Vars.enableAdsSupport) {
				F::AdsMgr.FrameUpdate();
				// Persist a burst of zoom commands once the 0.3 s transition settles.
				// Keeping file I/O out of FRAME_RENDER_START avoids adding render latency.
				if (F::AdsScopeRT.ConsumeSavedZoomDirty()) {
					nlohmann::json doc = NecolaConfig::LoadConfig();
					F::AdsMgr.SaveConfig(doc);
					NecolaConfig::SaveConfig(doc);
				}
			}
			break;
		}
		default: break;
	}
	
}


int __fastcall BaseClient::IN_KeyEvent::Detour(void* ecx, void* edx, int eventcode, int keynum, const char* pszCurrentBinding)
{
	if(F::ViewModelAddonEditorMgr.IsActive()
			&& F::ViewModelAddonEditorMgr.HandleKeyEvent(
				eventcode, keynum, pszCurrentBinding)) {
		return 0;
	}
	//spdlog::info("[BaseClient]IN_KeyEvent-> eventcode:[{}] keynum:[{}] pszCurrentBinding:[{}]", eventcode, keynum, pszCurrentBinding);
	
	// Handle menu keys
	if((keynum == 70 || keynum == 57) && F::MenuMgr.IsVisible() && eventcode == 1) {
		F::MenuMgr.Toggle();
	}
	if((keynum > 0 && keynum < 11) && eventcode == 1) {
		if(F::MenuMgr.IsVisible()) {
			// spdlog::info("[BaseClient]IN_KeyEvent-> eventcode:[{}] keynum:[{}] pszCurrentBinding:[{}]", eventcode, keynum, pszCurrentBinding);
			F::MenuMgr.ProcessKey(keynum - 1);
			return 0;
		}
	}

	// A Hold acquired from the physical middle press owns its raw key number.
	// Release it before normal binding handling so ADS1 can reverse immediately.
	if (eventcode == 0 && F::AdsMgr.OnZoomReleased(keynum)) return 0;

	// Consume wheel zoom only for an active Necola scope. Outside that exact
	// state the original input path remains untouched (weapon switching included).
	if (G::Vars.enableAdsSupport && G::Vars.adsScopeWheelZoom && eventcode == 1
		&& (keynum == MOUSE_WHEEL_UP || keynum == MOUSE_WHEEL_DOWN)) {
		if (F::AdsScopeRT.CanAdjustWheelZoom(F::AdsMgr.IsAdsActive())) {
			I::EngineClient->ClientCmd(keynum == MOUSE_WHEEL_UP
				? "necola_ads_scope_zoom_in"
				: "necola_ads_scope_zoom_out");
			return 0;
		}
	}
	
	const bool reloadPress = pszCurrentBinding && eventcode == 1
		&& strcmp(pszCurrentBinding, "+reload") == 0;
	if(reloadPress && G::Vars.enableAdsSupport
			&& G::Vars.adsDisableFireDuringTransition
			&& (F::AdsMgr.IsAdsTransitioning()
				|| F::AdsMgr.IsMixedTransitioning())) {
		return 0;
	}
	if(reloadPress && G::Vars.adsEmptyReload) {
		F::EmptyReloadMgr.OnReloadPressed();
	}

	// Physical middle mouse owns Necola's built-in ADS path independently of
	// its current bind string. Other command-specific behavior still requires
	// an exact binding match.
	if (G::Vars.enableAdsSupport) {
		const bool middleAdsPress = keynum == MOUSE_MIDDLE && eventcode == 1
			&& !G::Vars.adsDisableMiddleMouseToggle;
		if (middleAdsPress && F::AdsMgr.OnZoomPressed(keynum)) return 0;
		if (pszCurrentBinding) {
			// Block +attack/+attack2 during ADS/MIXED transitions. +reload is
			// handled above so EmptyReload snapshots only accepted inputs.
			if (G::Vars.adsDisableFireDuringTransition
					&& (F::AdsMgr.IsAdsTransitioning() || F::AdsMgr.IsMixedTransitioning())
					&& eventcode == 1
					&& (strcmp(pszCurrentBinding, "+attack") == 0
						|| strcmp(pszCurrentBinding, "+attack2") == 0)) {
				return 0;
			}
			if (!middleAdsPress && strcmp(pszCurrentBinding, "+use") == 0
					&& eventcode == 1) {
				// +use triggers MIXED toggle in any state (normal or ADS).
				if (!G::Vars.adsDisableUseToggle) F::AdsMgr.OnMixedPressed();
			}
		}
	}
	
	return Table.Original<FN>(Index)(ecx, edx, eventcode, keynum, pszCurrentBinding);
}

void BaseClient::Init()
{
	Table.Init(I::BaseClient);

	Table.Hook(&LevelInitPreEntity::Detour, LevelInitPreEntity::Index);
	Table.Hook(&LevelInitPostEntity::Detour, LevelInitPostEntity::Index);
	Table.Hook(&FrameStageNotify::Detour, FrameStageNotify::Index);
	ViewDrawScene::Init();
	Table.Hook(&IN_KeyEvent::Detour, IN_KeyEvent::Index);
	Table.Hook(&LevelShutdown::Detour, LevelShutdown::Index);
}
