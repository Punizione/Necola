#include "ViewModelAddonFixedPose.h"

#include "ViewModelAddonModelAccess.h"
#include "ViewModelAttachmentBridge.h"
#include "../../../sdk/l4d2/entities/IClientRenderable.h"

#include <cctype>
#include <cstring>
#include <utility>

namespace {

void ConcatTransforms(const matrix3x4_t& first, const matrix3x4_t& second,
		matrix3x4_t& output) {
	for(int row = 0; row < 3; ++row) {
		for(int column = 0; column < 3; ++column) {
			output[row][column] = first[row][0] * second[0][column]
				+ first[row][1] * second[1][column]
				+ first[row][2] * second[2][column];
		}
		output[row][3] = first[row][0] * second[0][3]
			+ first[row][1] * second[1][3]
			+ first[row][2] * second[2][3] + first[row][3];
	}
}

void QuaternionMatrix(const Quaternion quaternion, const Vector& position,
		matrix3x4_t& matrix) {
	const float x = quaternion[0], y = quaternion[1];
	const float z = quaternion[2], w = quaternion[3];
	matrix[0][0] = 1.0f - 2.0f * y * y - 2.0f * z * z;
	matrix[1][0] = 2.0f * x * y + 2.0f * w * z;
	matrix[2][0] = 2.0f * x * z - 2.0f * w * y;
	matrix[0][1] = 2.0f * x * y - 2.0f * w * z;
	matrix[1][1] = 1.0f - 2.0f * x * x - 2.0f * z * z;
	matrix[2][1] = 2.0f * y * z + 2.0f * w * x;
	matrix[0][2] = 2.0f * x * z + 2.0f * w * y;
	matrix[1][2] = 2.0f * y * z - 2.0f * w * x;
	matrix[2][2] = 1.0f - 2.0f * x * x - 2.0f * y * y;
	matrix[0][3] = position.x;
	matrix[1][3] = position.y;
	matrix[2][3] = position.z;
}

bool CaptureReferencePose(const model_t* model,
		std::vector<ViewModelAddonFixedPose::BoneMatrix>& bones) {
	const studiohdr_t* header = I::ModelInfo ? I::ModelInfo->GetStudiomodel(model) : nullptr;
	if(!header || header->numbones <= 0) return false;
	bones.resize(static_cast<std::size_t>(header->numbones));
	for(int index = 0; index < header->numbones; ++index) {
		const mstudiobone_t* bone =
			ViewModelAddonModelAccess::GetUsableBoneRecord(header, index);
		if(!bone || bone->parent < -1 || bone->parent >= index) {
			bones.clear();
			return false;
		}
		matrix3x4_t local{};
		QuaternionMatrix(bone->quat, bone->pos, local);
		if(bone->parent < 0) {
			std::memcpy(bones[static_cast<std::size_t>(index)].value,
				local, sizeof(local));
		} else {
			ConcatTransforms(bones[static_cast<std::size_t>(bone->parent)].value,
				local, bones[static_cast<std::size_t>(index)].value);
		}
	}
	return true;
}

bool IsCameraBoneName(const std::string& name) {
	const std::size_t separator = name.find_last_of('.');
	const std::string leaf = separator == std::string::npos
		? name : name.substr(separator + 1);
	constexpr char expected[] = "attach_camera";
	if(leaf.size() != sizeof(expected) - 1) return false;
	for(std::size_t index = 0; index < leaf.size(); ++index) {
		const auto character = static_cast<unsigned char>(leaf[index]);
		if(static_cast<char>(std::tolower(character)) != expected[index]) return false;
	}
	return true;
}

} // namespace

int ViewModelAddonFixedPoseResolver::FindFirstSequenceForActivity(
		C_BaseAnimating* entity, const studiohdr_t* header, int activity) {
	if(!entity || !header || header->numlocalseq <= 0
			|| !U::Offsets.m_dwGetSequenceActivity) return -1;
	for(int sequence = 0; sequence < header->numlocalseq; ++sequence) {
		if(entity->GetSequenceActivityOffset(sequence) == activity) return sequence;
	}
	return -1;
}

int ViewModelAddonFixedPoseResolver::ResolvePreviewIdleSequence(
		C_BaseAnimating* entity, const studiohdr_t* header, const char** source) {
	if(source) *source = "unavailable";
	if(!entity || !header) return -1;

	int sequence = FindFirstSequenceForActivity(entity, header, ACT_VM_IDLE);
	if(sequence >= 0) {
		if(source) *source = "raw-local-idle-activity";
		return sequence;
	}
	sequence = FindFirstSequenceForActivity(entity, header, ACT_VM_IDLE_SNIPER);
	if(sequence >= 0) {
		if(source) *source = "raw-local-idle-sniper-activity";
		return sequence;
	}

	struct EngineLookupCandidate {
		const char* value;
		const char* source;
	};
	static constexpr EngineLookupCandidate candidates[] = {
		{"idle", "engine-label-idle"},
		{"ACT_VM_IDLE", "engine-activity-idle"},
		{"idle_sniper", "engine-label-idle-sniper"},
		{"ACT_VM_IDLE_SNIPER", "engine-activity-idle-sniper"},
	};
	for(const auto& candidate : candidates) {
		sequence = entity->LookupSequence(candidate.value);
		if(sequence < 0) continue;
		if(source) *source = candidate.source;
		return sequence;
	}
	return -1;
}

int ViewModelAddonFixedPoseResolver::FindCameraBone(const studiohdr_t* header) {
	if(!header || header->numbones <= 0) return -1;
	for(int index = 0; index < header->numbones; ++index) {
		std::string name;
		if(ViewModelAddonModelAccess::CopyUsableBoneName(header, index, name)
				&& IsCameraBoneName(name)) return index;
	}
	return -1;
}

bool ViewModelAddonFixedPoseResolver::Capture(const model_t* model,
		int skin, int body, ViewModelAddonFixedPose& pose, std::string& error,
		bool allowReferencePoseFallback, int fixedSequence) {
	pose = ViewModelAddonFixedPose{};
	error.clear();
	if(!model || !I::ModelInfo || I::ModelInfo->GetModelType(model) != mod_studio) {
		error = "fixed-pose model is not a loaded studio model";
		return false;
	}
	const studiohdr_t* header = I::ModelInfo->GetStudiomodel(model);
	if(!header || header->numbones <= 0) {
		error = "fixed-pose model has no readable bone hierarchy";
		return false;
	}

	std::vector<ViewModelAddonFixedPose::BoneMatrix> captured(
		static_cast<std::size_t>(header->numbones));
	std::string entityError;
	C_ViewmodelAttachmentModel* entity = F::ViewModelAttachmentEntityBridge.Create(
		model, 1.0f, entityError, fixedSequence);
	if(entity) {
		entity->m_nSkin() = skin;
		entity->m_nBody() = body;
		F::ViewModelAttachmentEntityBridge.SetRootOrigin(entity, {});
		F::ViewModelAttachmentEntityBridge.SetRootAngles(entity, {});
		const bool capturedSequence = static_cast<IClientRenderable*>(entity)->SetupBones(
			reinterpret_cast<matrix3x4_t*>(captured.data()), header->numbones,
			BONE_USED_BY_ANYTHING,
			I::GlobalVars ? I::GlobalVars->curtime : 0.0f);
		F::ViewModelAttachmentEntityBridge.Release(entity);
		if(!capturedSequence) captured.clear();
	}
	if(captured.empty()) {
		if(!allowReferencePoseFallback || !CaptureReferencePose(model, captured)) {
			error = entityError.empty()
				? "could not capture fixed model pose" : entityError;
			return false;
		}
	}

	pose.model = model;
	pose.skin = skin;
	pose.body = body;
	pose.bones = std::move(captured);
	I::ModelInfo->GetModelRenderBounds(model, pose.mins, pose.maxs);
	return true;
}
