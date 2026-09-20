#pragma once

#include "../../../sdk/SDK.h"

namespace F {

struct ViewModelCameraQuaternion {
	float x = 0.0f;
	float y = 0.0f;
	float z = 0.0f;
	float w = 1.0f;
};

struct ViewModelCameraPose {
	Vector position{};
	ViewModelCameraQuaternion rotation{};
};

namespace ViewModelCameraTransform {

ViewModelCameraPose IdentityPose();
bool IsFinitePose(const ViewModelCameraPose& pose);
bool IsIdentityPose(const ViewModelCameraPose& pose);
bool NormalizePose(const ViewModelCameraPose& input, ViewModelCameraPose& output);
bool MatrixFromPose(const ViewModelCameraPose& pose, matrix3x4_t& matrix);
bool PoseFromRigidMatrix(const matrix3x4_t& matrix, ViewModelCameraPose& pose);
bool Compose(const ViewModelCameraPose& first,
	const ViewModelCameraPose& second, ViewModelCameraPose& output);
bool Invert(const ViewModelCameraPose& input, ViewModelCameraPose& output);
bool Interpolate(const ViewModelCameraPose& start,
	const ViewModelCameraPose& target, float fraction,
	ViewModelCameraPose& output);
bool CameraWorldPose(const Vector& origin, const Vector& angles,
	ViewModelCameraPose& output);
bool CameraWorldVectors(const ViewModelCameraPose& pose,
	Vector& origin, Vector& angles);

} // namespace ViewModelCameraTransform
} // namespace F
