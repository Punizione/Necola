#include "ViewModelCameraTransform.h"

#include <algorithm>
#include <cmath>

namespace {

constexpr float kAxisLengthEpsilon = 1.0e-6f;
constexpr float kOrthonormalTolerance = 1.0e-3f;
constexpr float kQuaternionEpsilon = 1.0e-8f;
constexpr float kIdentityTolerance = 1.0e-5f;

bool IsFiniteVector(const Vector& value) {
	return std::isfinite(value.x) && std::isfinite(value.y)
		&& std::isfinite(value.z);
}

bool IsFiniteQuaternion(const F::ViewModelCameraQuaternion& value) {
	return std::isfinite(value.x) && std::isfinite(value.y)
		&& std::isfinite(value.z) && std::isfinite(value.w);
}

bool NormalizeQuaternion(const F::ViewModelCameraQuaternion& input,
		F::ViewModelCameraQuaternion& output) {
	if(!IsFiniteQuaternion(input)) return false;
	const float lengthSquared = input.x * input.x + input.y * input.y
		+ input.z * input.z + input.w * input.w;
	if(!std::isfinite(lengthSquared) || lengthSquared <= kQuaternionEpsilon)
		return false;
	const float inverseLength = 1.0f / std::sqrt(lengthSquared);
	if(!std::isfinite(inverseLength)) return false;
	output = {input.x * inverseLength, input.y * inverseLength,
		input.z * inverseLength, input.w * inverseLength};
	return IsFiniteQuaternion(output);
}

float QuaternionDot(const F::ViewModelCameraQuaternion& left,
		const F::ViewModelCameraQuaternion& right) {
	return left.x * right.x + left.y * right.y
		+ left.z * right.z + left.w * right.w;
}

void QuaternionMatrix(const F::ViewModelCameraQuaternion& quaternion,
		const Vector& position, matrix3x4_t& matrix) {
	const float x = quaternion.x, y = quaternion.y;
	const float z = quaternion.z, w = quaternion.w;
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

bool NormalizeAxis(const Vector& input, Vector& output) {
	if(!IsFiniteVector(input)) return false;
	const float lengthSquared = input.Dot(input);
	if(!std::isfinite(lengthSquared)
			|| lengthSquared <= kAxisLengthEpsilon * kAxisLengthEpsilon)
		return false;
	const float inverseLength = 1.0f / std::sqrt(lengthSquared);
	if(!std::isfinite(inverseLength)) return false;
	output = input * inverseLength;
	return IsFiniteVector(output);
}

bool ValidateRigidBasis(const matrix3x4_t& matrix) {
	Vector axes[3];
	for(int column = 0; column < 3; ++column) {
		if(!NormalizeAxis(Vector{matrix[0][column], matrix[1][column],
				matrix[2][column]}, axes[column])) return false;
		const float lengthSquared = matrix[0][column] * matrix[0][column]
			+ matrix[1][column] * matrix[1][column]
			+ matrix[2][column] * matrix[2][column];
		if(std::fabs(lengthSquared - 1.0f) > kOrthonormalTolerance)
			return false;
	}
	if(std::fabs(axes[0].Dot(axes[1])) > kOrthonormalTolerance
			|| std::fabs(axes[0].Dot(axes[2])) > kOrthonormalTolerance
			|| std::fabs(axes[1].Dot(axes[2])) > kOrthonormalTolerance)
		return false;
	const float handedness = axes[0].Cross(axes[1]).Dot(axes[2]);
	return std::isfinite(handedness)
		&& handedness > 1.0f - kOrthonormalTolerance;
}

bool MatrixQuaternion(const matrix3x4_t& matrix,
		F::ViewModelCameraQuaternion& output) {
	F::ViewModelCameraQuaternion value{};
	const float trace = matrix[0][0] + matrix[1][1] + matrix[2][2];
	if(trace > 0.0f) {
		const float scale = std::sqrt(trace + 1.0f) * 2.0f;
		if(!std::isfinite(scale) || scale <= kQuaternionEpsilon) return false;
		value.w = 0.25f * scale;
		value.x = (matrix[2][1] - matrix[1][2]) / scale;
		value.y = (matrix[0][2] - matrix[2][0]) / scale;
		value.z = (matrix[1][0] - matrix[0][1]) / scale;
	} else if(matrix[0][0] > matrix[1][1]
			&& matrix[0][0] > matrix[2][2]) {
		const float scale = std::sqrt(1.0f + matrix[0][0]
			- matrix[1][1] - matrix[2][2]) * 2.0f;
		if(!std::isfinite(scale) || scale <= kQuaternionEpsilon) return false;
		value.w = (matrix[2][1] - matrix[1][2]) / scale;
		value.x = 0.25f * scale;
		value.y = (matrix[0][1] + matrix[1][0]) / scale;
		value.z = (matrix[0][2] + matrix[2][0]) / scale;
	} else if(matrix[1][1] > matrix[2][2]) {
		const float scale = std::sqrt(1.0f + matrix[1][1]
			- matrix[0][0] - matrix[2][2]) * 2.0f;
		if(!std::isfinite(scale) || scale <= kQuaternionEpsilon) return false;
		value.w = (matrix[0][2] - matrix[2][0]) / scale;
		value.x = (matrix[0][1] + matrix[1][0]) / scale;
		value.y = 0.25f * scale;
		value.z = (matrix[1][2] + matrix[2][1]) / scale;
	} else {
		const float scale = std::sqrt(1.0f + matrix[2][2]
			- matrix[0][0] - matrix[1][1]) * 2.0f;
		if(!std::isfinite(scale) || scale <= kQuaternionEpsilon) return false;
		value.w = (matrix[1][0] - matrix[0][1]) / scale;
		value.x = (matrix[0][2] + matrix[2][0]) / scale;
		value.y = (matrix[1][2] + matrix[2][1]) / scale;
		value.z = 0.25f * scale;
	}
	return NormalizeQuaternion(value, output);
}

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

void InvertRigidMatrix(const matrix3x4_t& input, matrix3x4_t& output) {
	for(int row = 0; row < 3; ++row) {
		for(int column = 0; column < 3; ++column)
			output[row][column] = input[column][row];
		output[row][3] = -(output[row][0] * input[0][3]
			+ output[row][1] * input[1][3]
			+ output[row][2] * input[2][3]);
	}
}

void AngleMatrix(const Vector& angles, const Vector& position,
		matrix3x4_t& matrix) {
	const float pitch = DEG2RADF(angles.x);
	const float yaw = DEG2RADF(angles.y);
	const float roll = DEG2RADF(angles.z);
	const float sp = std::sin(pitch), cp = std::cos(pitch);
	const float sy = std::sin(yaw), cy = std::cos(yaw);
	const float sr = std::sin(roll), cr = std::cos(roll);
	matrix[0][0] = cp * cy;
	matrix[1][0] = cp * sy;
	matrix[2][0] = -sp;
	matrix[0][1] = sr * sp * cy + cr * -sy;
	matrix[1][1] = sr * sp * sy + cr * cy;
	matrix[2][1] = sr * cp;
	matrix[0][2] = cr * sp * cy + -sr * -sy;
	matrix[1][2] = cr * sp * sy + -sr * cy;
	matrix[2][2] = cr * cp;
	matrix[0][3] = position.x;
	matrix[1][3] = position.y;
	matrix[2][3] = position.z;
}

void MatrixAngles(const matrix3x4_t& matrix, Vector& angles) {
	const float horizontal = std::sqrt(matrix[0][0] * matrix[0][0]
		+ matrix[1][0] * matrix[1][0]);
	angles.x = RAD2DEGF(std::atan2(-matrix[2][0], horizontal));
	if(horizontal > kAxisLengthEpsilon) {
		angles.y = RAD2DEGF(std::atan2(matrix[1][0], matrix[0][0]));
		angles.z = RAD2DEGF(std::atan2(matrix[2][1], matrix[2][2]));
	} else {
		// At pitch +/-90 degrees yaw and roll are coupled. Choose roll zero and
		// preserve the equivalent orientation in yaw instead of amplifying noise.
		angles.y = RAD2DEGF(std::atan2(-matrix[0][1], matrix[1][1]));
		angles.z = 0.0f;
	}
}

} // namespace

namespace F::ViewModelCameraTransform {

ViewModelCameraPose IdentityPose() {
	return ViewModelCameraPose{};
}

bool IsFinitePose(const ViewModelCameraPose& pose) {
	if(!IsFiniteVector(pose.position) || !IsFiniteQuaternion(pose.rotation))
		return false;
	const float lengthSquared = QuaternionDot(pose.rotation, pose.rotation);
	return std::isfinite(lengthSquared) && lengthSquared > kQuaternionEpsilon;
}

bool IsIdentityPose(const ViewModelCameraPose& pose) {
	ViewModelCameraPose normalized{};
	if(!NormalizePose(pose, normalized)) return false;
	const float absoluteW = std::fabs(normalized.rotation.w);
	return normalized.position.IsZero(kIdentityTolerance)
		&& std::fabs(normalized.rotation.x) <= kIdentityTolerance
		&& std::fabs(normalized.rotation.y) <= kIdentityTolerance
		&& std::fabs(normalized.rotation.z) <= kIdentityTolerance
		&& std::fabs(absoluteW - 1.0f) <= kIdentityTolerance;
}

bool NormalizePose(const ViewModelCameraPose& input, ViewModelCameraPose& output) {
	output = IdentityPose();
	if(!IsFiniteVector(input.position)
			|| !NormalizeQuaternion(input.rotation, output.rotation)) return false;
	output.position = input.position;
	return true;
}

bool MatrixFromPose(const ViewModelCameraPose& pose, matrix3x4_t& matrix) {
	ViewModelCameraPose normalized{};
	if(!NormalizePose(pose, normalized)) return false;
	QuaternionMatrix(normalized.rotation, normalized.position, matrix);
	return ValidateRigidBasis(matrix);
}

bool PoseFromRigidMatrix(const matrix3x4_t& matrix, ViewModelCameraPose& pose) {
	pose = IdentityPose();
	const Vector position{matrix[0][3], matrix[1][3], matrix[2][3]};
	if(!IsFiniteVector(position) || !ValidateRigidBasis(matrix)) return false;
	ViewModelCameraQuaternion rotation{};
	if(!MatrixQuaternion(matrix, rotation)) return false;
	pose.position = position;
	pose.rotation = rotation;
	return true;
}

bool Compose(const ViewModelCameraPose& first,
		const ViewModelCameraPose& second, ViewModelCameraPose& output) {
	matrix3x4_t firstMatrix{};
	matrix3x4_t secondMatrix{};
	matrix3x4_t combined{};
	if(!MatrixFromPose(first, firstMatrix) || !MatrixFromPose(second, secondMatrix))
		return false;
	ConcatTransforms(firstMatrix, secondMatrix, combined);
	return PoseFromRigidMatrix(combined, output);
}

bool Invert(const ViewModelCameraPose& input, ViewModelCameraPose& output) {
	matrix3x4_t matrix{};
	matrix3x4_t inverse{};
	if(!MatrixFromPose(input, matrix)) return false;
	InvertRigidMatrix(matrix, inverse);
	return PoseFromRigidMatrix(inverse, output);
}

bool Interpolate(const ViewModelCameraPose& start,
		const ViewModelCameraPose& target, float fraction,
		ViewModelCameraPose& output) {
	output = IdentityPose();
	if(!std::isfinite(fraction)) return false;
	ViewModelCameraPose normalizedStart{};
	ViewModelCameraPose normalizedTarget{};
	if(!NormalizePose(start, normalizedStart)
			|| !NormalizePose(target, normalizedTarget)) return false;
	const float clamped = std::clamp(fraction, 0.0f, 1.0f);
	output.position = normalizedStart.position
		+ (normalizedTarget.position - normalizedStart.position) * clamped;

	ViewModelCameraQuaternion targetRotation = normalizedTarget.rotation;
	float dot = QuaternionDot(normalizedStart.rotation, targetRotation);
	if(dot < 0.0f) {
		dot = -dot;
		targetRotation = {-targetRotation.x, -targetRotation.y,
			-targetRotation.z, -targetRotation.w};
	}
	dot = std::clamp(dot, -1.0f, 1.0f);
	ViewModelCameraQuaternion interpolated{};
	if(dot > 0.9995f) {
		interpolated = {
			normalizedStart.rotation.x
				+ (targetRotation.x - normalizedStart.rotation.x) * clamped,
			normalizedStart.rotation.y
				+ (targetRotation.y - normalizedStart.rotation.y) * clamped,
			normalizedStart.rotation.z
				+ (targetRotation.z - normalizedStart.rotation.z) * clamped,
			normalizedStart.rotation.w
				+ (targetRotation.w - normalizedStart.rotation.w) * clamped};
	} else {
		const float theta = std::acos(dot);
		const float sine = std::sin(theta);
		if(!std::isfinite(theta) || !std::isfinite(sine)
				|| std::fabs(sine) <= kQuaternionEpsilon) return false;
		const float startWeight = std::sin((1.0f - clamped) * theta) / sine;
		const float targetWeight = std::sin(clamped * theta) / sine;
		interpolated = {
			normalizedStart.rotation.x * startWeight
				+ targetRotation.x * targetWeight,
			normalizedStart.rotation.y * startWeight
				+ targetRotation.y * targetWeight,
			normalizedStart.rotation.z * startWeight
				+ targetRotation.z * targetWeight,
			normalizedStart.rotation.w * startWeight
				+ targetRotation.w * targetWeight};
	}
	if(!NormalizeQuaternion(interpolated, output.rotation)) return false;
	return IsFinitePose(output);
}

bool CameraWorldPose(const Vector& origin, const Vector& angles,
		ViewModelCameraPose& output) {
	output = IdentityPose();
	if(!IsFiniteVector(origin) || !IsFiniteVector(angles)) return false;
	matrix3x4_t matrix{};
	AngleMatrix(angles, origin, matrix);
	return PoseFromRigidMatrix(matrix, output);
}

bool CameraWorldVectors(const ViewModelCameraPose& pose,
		Vector& origin, Vector& angles) {
	origin = Vector{};
	angles = Vector{};
	matrix3x4_t matrix{};
	if(!MatrixFromPose(pose, matrix)) return false;
	origin = Vector{matrix[0][3], matrix[1][3], matrix[2][3]};
	MatrixAngles(matrix, angles);
	return IsFiniteVector(origin) && IsFiniteVector(angles);
}

} // namespace F::ViewModelCameraTransform
