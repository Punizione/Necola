#pragma once

#include "../../../sdk/SDK.h"
#include "../../../sdk/l4d2/includes/viewsetup.h"
#include "../../../sdk/l4d2/interfaces/CallQueue.h"
#include "../../../libs/json.hpp"

#include <string>
#include <unordered_map>
#include <vector>

namespace F {

class ScopeMaterialOverridePacket;

class AdsScopeRenderTarget {
public:
    static constexpr const char* TextureName = "_rt_NecolaADSScope";
    // RT size is runtime-configurable: AdsSupport.ScopeRenderTargetSize in
    // kpatch.ini (empty/invalid → 512; only 256/512/1024 accepted).

    // Installs before the engine closes its native render-target allocation
    // window. The detour creates TextureName immediately before the engine's
    // own EndRenderTargetAllocation call.
    bool InstallNativeAllocationHook();
    void OnNativeRenderTargetAllocation(IMaterialSystem* materialSystem);

    void Init();
    void Shutdown();
    void OnLevelInit();
    void OnLevelShutdown();
    void OnFeatureEnabledChanged(bool enabled, bool adsActive);

    // Frame-stage callbacks only track which local viewmodel is expected. The
    // material consumer is confirmed later from the model that is actually
    // submitted to DrawModelExecute.
    void OnViewModelModelChanged(C_BaseViewModel* viewModel, bool adsActive);
    void UpdateMaterialBinding(bool adsActive);

    bool CanAdjustZoom(bool adsActive) const;
    bool CanAdjustWheelZoom(bool adsActive) const;
    bool AdjustZoom(int direction, bool adsActive);
    void SetSaveZoom(bool enabled);
    bool ConsumeSavedZoomDirty();
    void LoadZoomConfig(const nlohmann::json& doc);
    void SaveZoomConfig(nlohmann::json& doc) const;

    struct DrawOverrideHandle {
        DrawOverrideHandle() = default;
        DrawOverrideHandle(const DrawOverrideHandle&) = delete;
        DrawOverrideHandle& operator=(const DrawOverrideHandle&) = delete;

    private:
        friend class AdsScopeRenderTarget;

        enum class Mode : unsigned char {
            None,
            Synchronous,
            Queued,
        };

        void Reset()
        {
            mode = Mode::None;
            packet = nullptr;
            restoreFunctor = nullptr;
            renderContext = nullptr;
            callQueue = nullptr;
        }

        Mode mode = Mode::None;
        ScopeMaterialOverridePacket* packet = nullptr;
        CFunctor* restoreFunctor = nullptr;
        IMatRenderContext* renderContext = nullptr;
        ICallQueue* callQueue = nullptr;
    };

    // Scope material overrides are draw-scoped to the local viewmodel. Queued
    // contexts submit Apply and Restore around the engine's queued draw;
    // synchronous contexts retain the immediate path.
    bool BeginScopeViewModelDraw(const ModelRenderInfo_t& info,
                                 DrawOverrideHandle& handle);
    void EndScopeViewModelDraw(DrawOverrideHandle& handle);
    // Called after the original ViewModel DrawModelExecute has completed, so
    // lazy material initialization cannot become a permanently cached miss.
    void ObserveViewModelDraw(const DrawModelState_t& state,
                              const ModelRenderInfo_t& info);

    // Prepares an ADS-only narrow-FOV view for the monitor-style scene pass.
    // Render-view stack ownership stays with the ViewDrawScene hook. The first
    // pass may run before consumer discovery; a completed negative scan gates
    // all later passes for the same ViewModel draw identity.
    bool BeginScopePass(const CViewSetup& mainView, bool adsActive,
                        CViewSetup& scopeView, ITexture*& renderTarget);
    void EndScopePass();

    float GetZoom() const { return m_zoom; }
    float GetTargetZoom() const { return m_zoomTarget; }

private:
    struct MaterialBinding {
        IMaterial* material = nullptr;
        ITexture* originalTexture = nullptr;
        VMatrix originalTransform = {};
        VMatrix scopeTransform = {};
        bool replaceBaseTexture = false;
        bool originalTransformUndefined = false;
    };

    bool EnsureRenderTarget();
    void ClearMaterialBindings();
    void ClearMaterialCache();
    struct ScanStageTiming {
        double getModelMaterialsMs = 0.0;
        double uvLegacyMs = 0.0;
        double uvDirectMs = 0.0;
    };
    bool ScanDrawnModelMaterialsBody(const DrawModelState_t& state,
                                     const ModelRenderInfo_t& info,
                                     ScanStageTiming& timing);
    bool ScanDrawnModelMaterials(const DrawModelState_t& state,
                                 const ModelRenderInfo_t& info);
    void NormalizeConfig();
    void BeginScopeSession();
    void UpdateZoomTransition();
    void SaveCurrentModelZoom();
    bool HasActiveConsumer() const;
    float CalculateScopeFov(float mainFov) const;
    static bool TextureNameEquals(const ITexture* texture, const char* expected);
    static std::string NormalizeModelZoomKey(const char* modelName);
    // Per-identity consumer scan cache. The scan's single engine-facing cost is
    // one GetModelMaterials enumeration (measured ~282 ms on an 87-material
    // model), so its payload is parked per (model, skin, body) identity and
    // re-adopted without re-enumeration when the identity returns (e.g. weapon
    // switch A→B→A). A bare has-consumer boolean is not enough: the per-draw
    // override application needs the cached binding payload.
    struct ScanCacheEntry {
        std::vector<MaterialBinding> bindings;  // AddRef ownership lives here while parked
    };
    static constexpr std::size_t kMaxScanCacheEntries = 8;
    std::unordered_map<std::string, ScanCacheEntry> m_scanCache;
    std::string m_activeScanCacheKey;
    static std::string BuildScanCacheKey(const model_t* model, int skin, int body);
    static void ReleaseBindingList(std::vector<MaterialBinding>& bindings);
    void ParkActiveScanIntoCache();

    ITexture* m_renderTarget = nullptr;
    std::vector<MaterialBinding> m_materialBindings;
    std::unordered_map<std::string, float> m_savedZoomByModel;
    std::string m_activeZoomModelKey;
    int m_viewModelModelIndex = -1;
    int m_viewModelEntityIndex = -1;
    const model_t* m_drawnModel = nullptr;
    int m_drawnSkin = -1;
    int m_drawnBody = -1;
    int m_lastRenderedFrame = -1;
    int m_lastZoomCommandFrame = -1;
    float m_zoom = 2.0f;
    float m_zoomStart = 2.0f;
    float m_zoomTarget = 2.0f;
    float m_zoomTransitionStartTime = 0.0f;
    bool m_consumerScanComplete = false;
    bool m_consumerProbePassRendered = false;
    bool m_legacyDiagnosticDrawLogged = false;
    // Diagnostic material inventory is logged once per model (survives session
    // teardown) so per-session rescan cycles cannot spam the log.
    std::string m_diagInventoryLoggedModelKey;
    bool m_drawOverrideActive = false;
    bool m_invalidCallQueueLogged = false;
    void* m_verifiedCallQueueVtable = nullptr;
    bool m_scopeSessionActive = false;
    bool m_zoomAdjustedThisSession = false;
    bool m_zoomTransitionActive = false;
    bool m_savedZoomDirty = false;
    bool m_initialized = false;
    bool m_renderTargetCreateAttempted = false;
    bool m_renderTargetReadyLogged = false;
    bool m_nativeAllocationHookInstalled = false;
    bool m_nativeAllocationObserved = false;
    bool m_nativeAllocationMissingReported = false;
    bool m_scopePassLogged = false;
    bool m_scopePassActive = false;
};

inline AdsScopeRenderTarget AdsScopeRT;

} // namespace F
