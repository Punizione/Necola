#pragma once

#include "../../../sdk/SDK.h"

#include <string>
#include <vector>

struct ViewModelAddonFixedPose {
	struct BoneMatrix {
		matrix3x4_t value{};
	};

	const model_t* model = nullptr;
	int skin = 0;
	int body = 0;
	float scale = 1.0f;
	std::vector<BoneMatrix> bones;
	Vector mins{};
	Vector maxs{};
	bool usesVisibleMeshBounds = false;
};

static_assert(sizeof(ViewModelAddonFixedPose::BoneMatrix) == sizeof(matrix3x4_t));

namespace ViewModelAddonFixedPoseResolver {

int FindFirstSequenceForActivity(C_BaseAnimating* entity,
	const studiohdr_t* header, int activity);

int ResolvePreviewIdleSequence(C_BaseAnimating* entity,
	const studiohdr_t* header, const char** source = nullptr);

int FindCameraBone(const studiohdr_t* header);

bool Capture(const model_t* model, int skin, int body,
	ViewModelAddonFixedPose& pose, std::string& error,
	bool allowReferencePoseFallback = true, int fixedSequence = -1);

} // namespace ViewModelAddonFixedPoseResolver
