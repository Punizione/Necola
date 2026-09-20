#pragma once

#include "../../../sdk/l4d2/entities/C_BaseAnimating.h"

#include <cstddef>
#include <string>

// Owns the retail-only construction details for client-side viewmodel attachment
// entities. Public engine behavior remains exposed through the canonical SDK entity
// declarations; only allocation and construction require private entry points.
class ViewModelAttachmentBridge {
public:
	bool Initialize();
	void Shutdown();

	C_ViewmodelAttachmentModel* Create(const model_t* model, float scale,
		std::string& error, int fixedSequence = -1) const;
	void Release(C_ViewmodelAttachmentModel*& entity) const;
	bool SetRootOrigin(C_ViewmodelAttachmentModel* entity,
		const Vector& origin) const;
	bool SetRootAngles(C_ViewmodelAttachmentModel* entity,
		const Vector& angles) const;
	bool SetLoopSequence(C_ViewmodelAttachmentModel* entity,
		int sequence, int& selectedSequence) const;
	int DrawInViewModelPass(C_ViewmodelAttachmentModel* entity, int flags) const;

	bool Available() const { return m_available; }
	const std::string& Status() const { return m_status; }

private:
	using AllocateFn = void*(__cdecl*)(std::size_t);
	using ConstructorFn = C_ViewmodelAttachmentModel*(__thiscall*)(void*);

	AllocateFn m_allocate = nullptr;
	ConstructorFn m_constructor = nullptr;
	bool m_available = false;
	std::string m_status = "not initialized";
};

namespace F { inline ViewModelAttachmentBridge ViewModelAttachmentEntityBridge; }
