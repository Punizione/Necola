#include "ViewModelCameraController.h"

#include <algorithm>
#include <cmath>

namespace F {

bool ViewModelCameraController::IsFiniteVector(const Vector& value) {
	return std::isfinite(value.x) && std::isfinite(value.y)
		&& std::isfinite(value.z);
}

void ViewModelCameraController::ResetImmediate() {
	m_active = false;
	m_transitioning = false;
	m_transitionStartTime = 0.0f;
	m_current = ViewModelCameraTransform::IdentityPose();
	m_start = ViewModelCameraTransform::IdentityPose();
	m_target = ViewModelCameraTransform::IdentityPose();
}

void ViewModelCameraController::Initialize() {
	ResetImmediate();
	m_hookAvailable = false;
}

void ViewModelCameraController::Shutdown() {
	ResetImmediate();
	m_hookAvailable = false;
}

void ViewModelCameraController::OnLevelInit() {
	ResetImmediate();
}

void ViewModelCameraController::OnLevelShutdown() {
	ResetImmediate();
}

void ViewModelCameraController::SetHookAvailable(bool available) {
	if(!available) ResetImmediate();
	m_hookAvailable = available;
}

void ViewModelCameraController::Sample(float now) {
	if(!m_transitioning) return;
	const float fraction = std::clamp(
		(now - m_transitionStartTime) / TransitionDuration, 0.0f, 1.0f);
	if(!ViewModelCameraTransform::Interpolate(
			m_start, m_target, fraction, m_current)) {
		ResetImmediate();
		return;
	}
	if(fraction < 1.0f) return;

	m_current = m_target;
	m_transitioning = false;
	if(ViewModelCameraTransform::IsIdentityPose(m_target))
		m_active = false;
}

bool ViewModelCameraController::SetTargetPose(const ViewModelCameraPose& target) {
	ViewModelCameraPose normalizedTarget{};
	if(!m_hookAvailable || !I::GlobalVars
			|| !ViewModelCameraTransform::NormalizePose(target, normalizedTarget))
		return false;
	const float now = I::GlobalVars->curtime;
	if(!std::isfinite(now)) return false;

	Sample(now);
	if(!ViewModelCameraTransform::IsFinitePose(m_current)) {
		ResetImmediate();
		return false;
	}
	m_start = m_current;
	m_target = normalizedTarget;
	m_transitionStartTime = now;
	m_transitioning = true;
	m_active = true;
	return true;
}

bool ViewModelCameraController::RebaseAndSetTargetPose(
		const ViewModelCameraPose& current, const ViewModelCameraPose& target) {
	ViewModelCameraPose normalizedCurrent{};
	ViewModelCameraPose normalizedTarget{};
	if(!m_hookAvailable || !I::GlobalVars
			|| !ViewModelCameraTransform::NormalizePose(current, normalizedCurrent)
			|| !ViewModelCameraTransform::NormalizePose(target, normalizedTarget))
		return false;
	const float now = I::GlobalVars->curtime;
	if(!std::isfinite(now)) return false;

	// Mode C changes the controller from the diagnostic world-space convention
	// to a view-local convention at its first camera callback. Rebase the sampled
	// current offset without changing its visible world-space result, then begin
	// the ordinary fixed-duration transition toward the locked local target.
	m_current = normalizedCurrent;
	m_start = normalizedCurrent;
	m_target = normalizedTarget;
	m_transitionStartTime = now;
	m_transitioning = true;
	m_active = true;
	return true;
}

bool ViewModelCameraController::SetTargetOffset(const Vector& target) {
	if(!IsFiniteVector(target)) return false;
	ViewModelCameraPose pose = ViewModelCameraTransform::IdentityPose();
	pose.position = target;
	return SetTargetPose(pose);
}

bool ViewModelCameraController::RebaseAndSetTargetOffset(
		const Vector& current, const Vector& target) {
	if(!IsFiniteVector(current) || !IsFiniteVector(target)) return false;
	ViewModelCameraPose currentPose = ViewModelCameraTransform::IdentityPose();
	ViewModelCameraPose targetPose = ViewModelCameraTransform::IdentityPose();
	currentPose.position = current;
	targetPose.position = target;
	return RebaseAndSetTargetPose(currentPose, targetPose);
}

bool ViewModelCameraController::ResetTargetOffset() {
	return ResetTargetPose();
}

bool ViewModelCameraController::ResetTargetPose() {
	return SetTargetPose(ViewModelCameraTransform::IdentityPose());
}

bool ViewModelCameraController::SampleCurrentPose(
		ViewModelCameraPose& current, bool& transitioning) {
	current = ViewModelCameraTransform::IdentityPose();
	transitioning = false;
	if(!m_hookAvailable || !I::GlobalVars) return false;
	const float now = I::GlobalVars->curtime;
	if(!std::isfinite(now)) return false;
	Sample(now);
	if(!ViewModelCameraTransform::IsFinitePose(m_current)) {
		ResetImmediate();
		return false;
	}
	current = m_current;
	transitioning = m_transitioning;
	return true;
}

bool ViewModelCameraController::SampleCurrentOffset(
		Vector& current, bool& transitioning) {
	current = Vector{};
	ViewModelCameraPose pose{};
	if(!SampleCurrentPose(pose, transitioning)
			|| !ViewModelCameraTransform::IsIdentityPose(
				ViewModelCameraPose{Vector{}, pose.rotation})) return false;
	current = pose.position;
	return IsFiniteVector(current);
}

Vector ViewModelCameraController::AdjustViewModelOrigin(
		C_BasePlayer* player, const Vector& originalOrigin) {
	// Keep the normal path to one cached-state branch. Interface lookups and
	// interpolation are entered only while a diagnostic offset is active.
	if(!m_active) return originalOrigin;
	if(!player || !I::EngineClient || !I::ClientEntityList || !I::GlobalVars)
		return originalOrigin;
	auto* localEntity = I::ClientEntityList->GetClientEntity(
		I::EngineClient->GetLocalPlayer());
	if(!localEntity || localEntity->As<C_BasePlayer*>() != player)
		return originalOrigin;

	const float now = I::GlobalVars->curtime;
	if(!std::isfinite(now) || !IsFiniteVector(originalOrigin)) {
		ResetImmediate();
		return originalOrigin;
	}
	Sample(now);
	if(!m_active) return originalOrigin;
	if(!ViewModelCameraTransform::IsIdentityPose(
			ViewModelCameraPose{Vector{}, m_current.rotation})) return originalOrigin;

	const Vector adjusted = originalOrigin + m_current.position;
	if(!IsFiniteVector(adjusted)) {
		ResetImmediate();
		return originalOrigin;
	}
	return adjusted;
}

bool ViewModelCameraController::AdjustViewModelCamera(C_BasePlayer* player,
		const Vector& originalOrigin, const Vector& originalAngles,
		Vector& adjustedOrigin, Vector& adjustedAngles) {
	adjustedOrigin = originalOrigin;
	adjustedAngles = originalAngles;
	if(!m_active) return IsFiniteVector(originalOrigin)
		&& IsFiniteVector(originalAngles);
	if(!player || !I::EngineClient || !I::ClientEntityList || !I::GlobalVars
			|| !IsFiniteVector(originalOrigin) || !IsFiniteVector(originalAngles))
		return false;
	auto* localEntity = I::ClientEntityList->GetClientEntity(
		I::EngineClient->GetLocalPlayer());
	if(!localEntity || localEntity->As<C_BasePlayer*>() != player) return false;
	const float now = I::GlobalVars->curtime;
	if(!std::isfinite(now)) return false;
	Sample(now);
	if(!m_active) return true;
	ViewModelCameraPose rawWorld{};
	ViewModelCameraPose adjustedWorld{};
	if(!ViewModelCameraTransform::CameraWorldPose(
			originalOrigin, originalAngles, rawWorld)
			|| !ViewModelCameraTransform::Compose(
				rawWorld, m_current, adjustedWorld)
			|| !ViewModelCameraTransform::CameraWorldVectors(
				adjustedWorld, adjustedOrigin, adjustedAngles)) {
		ResetImmediate();
		adjustedOrigin = originalOrigin;
		adjustedAngles = originalAngles;
		return false;
	}
	return true;
}

} // namespace F
