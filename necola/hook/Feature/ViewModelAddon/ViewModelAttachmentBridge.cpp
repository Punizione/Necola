#include "ViewModelAttachmentBridge.h"

#include "../../Vars.h"
#include <windows.h>

#include <cmath>
#include <cstdint>

#include <spdlog/spdlog.h>

namespace {

// Verified against the current x86 retail client.dll C_ViewmodelAttachmentModel
// constructor. Never replace this with sizeof(C_ViewmodelAttachmentModel): the
// canonical declaration deliberately excludes private retail storage.
constexpr std::size_t RETAIL_ATTACHMENT_ENTITY_BYTES = 0x960;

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

} // namespace

bool ViewModelAttachmentBridge::Initialize() {
	Shutdown();
	const auto allocateAddress = static_cast<std::uintptr_t>(U::Offsets.m_dwClientEntityAllocate);
	const auto constructorAddress = static_cast<std::uintptr_t>(
		U::Offsets.m_dwViewmodelAttachmentModelConstructor);
	if(!IsExecutableClientAddress(allocateAddress)
			|| !IsExecutableClientAddress(constructorAddress)
			|| !IsExecutableClientAddress(U::Offsets.m_dwSetModelPointer)
			|| !IsExecutableClientAddress(U::Offsets.m_dwSetLocalOrigin)
			|| !IsExecutableClientAddress(U::Offsets.m_dwSetLocalAngles)
			|| !IsExecutableClientAddress(U::Offsets.m_dwSetSequence)
			|| !IsExecutableClientAddress(U::Offsets.m_dwLookupSequence)) {
		m_status = "retail viewmodel attachment entity ABI unavailable";
		if(G::Vars.viewModelAddonLog)
			spdlog::warn("[ViewModelAddon] {}", m_status);
		return false;
	}
	m_allocate = reinterpret_cast<AllocateFn>(allocateAddress);
	m_constructor = reinterpret_cast<ConstructorFn>(constructorAddress);
	m_available = true;
	m_status = "retail viewmodel attachment entity ABI ready";
	if(G::Vars.viewModelAddonLog)
		spdlog::info("[ViewModelAddon] {}", m_status);
	return true;
}

void ViewModelAttachmentBridge::Shutdown() {
	m_allocate = nullptr;
	m_constructor = nullptr;
	m_available = false;
	m_status = "retail viewmodel attachment entity ABI closed";
}

C_ViewmodelAttachmentModel* ViewModelAttachmentBridge::Create(
		const model_t* model, float scale, std::string& error,
		int fixedSequence) const {
	error.clear();
	if(!m_available || !m_allocate || !m_constructor) {
		error = m_status;
		return nullptr;
	}
	if(!model || !std::isfinite(scale) || scale <= 0.0f) {
		error = "invalid viewmodel attachment entity arguments";
		return nullptr;
	}
	void* storage = m_allocate(RETAIL_ATTACHMENT_ENTITY_BYTES);
	if(!storage) {
		error = "retail client entity allocation failed";
		return nullptr;
	}
	auto* entity = m_constructor(storage);
	if(!entity) {
		error = "retail viewmodel attachment construction failed";
		return nullptr;
	}
	// Arbitrary addon MDLs are loaded in the client model cache but are not in
	// modelprecache. A non-null path would make the retail initializer query a
	// model index and reject them. Register the client entity model-less first,
	// then attach the already loaded model_t through the retail pointer setter.
	if(!entity->InitializeAsClientEntity(nullptr, 1)) {
		entity->Release();
		error = "model-less InitializeAsClientEntity failed";
		return nullptr;
	}
	if(!entity->SetModelPointerRetail(model)) {
		entity->Release();
		error = "SetModelPointer rejected the loaded attachment model";
		return nullptr;
	}
	// The retail helper assumes native parent-wide bone merge. Necola attaches to
	// one selected parent bone with an arbitrary local transform, so its own
	// SetupBones path must evaluate the addon's hierarchy instead.
	entity->m_fEffects() &= ~(EF_BONEMERGE | EF_BONEMERGE_FASTCULL);
	entity->m_fEffects() |= EF_NODRAW;

	int sequence = fixedSequence;
	if(sequence < 0) sequence = entity->LookupSequence("idle");
	if(sequence < 0) sequence = entity->LookupSequence("loop");
	if(sequence < 0 || !entity->SetSequenceRetail(sequence)) {
		entity->Release();
		error = fixedSequence >= 0
			? "requested fixed-pose sequence is unavailable"
			: "attachment model has no usable idle/loop sequence";
		return nullptr;
	}
	entity->m_flPlaybackRate() = 1.0f;
	entity->m_flCycle() = 0.0f;
	entity->m_flModelScale() = scale;
	entity->m_bClientSideAnimation() = false;
	return entity;
}

void ViewModelAttachmentBridge::Release(C_ViewmodelAttachmentModel*& entity) const {
	if(!entity) return;
	entity->Release();
	entity = nullptr;
}

bool ViewModelAttachmentBridge::SetRootOrigin(C_ViewmodelAttachmentModel* entity,
		const Vector& origin) const {
	return entity && entity->SetLocalOriginRetail(origin);
}

bool ViewModelAttachmentBridge::SetRootAngles(C_ViewmodelAttachmentModel* entity,
		const Vector& angles) const {
	return entity && entity->SetLocalAnglesRetail(angles);
}

bool ViewModelAttachmentBridge::SetLoopSequence(C_ViewmodelAttachmentModel* entity,
		int sequence, int& selectedSequence) const {
	if(!entity || sequence < 0) return false;
	if(selectedSequence == sequence) return true;
	if(!entity->SetSequenceRetail(sequence)) return false;
	entity->m_flCycle() = 0.0f;
	selectedSequence = sequence;
	return true;
}

int ViewModelAttachmentBridge::DrawInViewModelPass(
		C_ViewmodelAttachmentModel* entity, int flags) const {
	if(!entity) return 0;

	// Retail viewmodel attachments remain EF_NODRAW while registered with the
	// normal client leaf system. The owning viewmodel opens this exact visibility
	// window around the attachment entity's own DrawModel call, then closes it
	// again. Going through IClientRenderable here is important: C_BaseAnimating
	// creates its model instance and performs its native DrawModelSetup lifecycle.
	const bool restoreNoDraw = (entity->m_fEffects() & EF_NODRAW) != 0;
	entity->m_fEffects() &= ~EF_NODRAW;

	RenderableInstance_t instance{};
	instance.m_nAlpha = 255;
	const int result = static_cast<IClientRenderable*>(entity)->DrawModel(flags, instance);

	if(restoreNoDraw) entity->m_fEffects() |= EF_NODRAW;
	return result;
}
