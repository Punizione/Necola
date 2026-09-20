#pragma once

#include "ViewModelCameraTransform.h"

namespace F {

class ViewModelCameraController {
public:
	static constexpr float TransitionDuration = 0.2f;

	void Initialize();
	void Shutdown();
	void OnLevelInit();
	void OnLevelShutdown();
	void SetHookAvailable(bool available);
	bool Available() const { return m_hookAvailable; }

	bool SetTargetOffset(const Vector& target);
	bool RebaseAndSetTargetOffset(const Vector& current,
		const Vector& target);
	bool ResetTargetOffset();
	bool SampleCurrentOffset(Vector& current, bool& transitioning);
	bool SetTargetPose(const ViewModelCameraPose& target);
	bool RebaseAndSetTargetPose(const ViewModelCameraPose& current,
		const ViewModelCameraPose& target);
	bool ResetTargetPose();
	bool SampleCurrentPose(ViewModelCameraPose& current, bool& transitioning);
	void ResetImmediate();
	Vector AdjustViewModelOrigin(C_BasePlayer* player, const Vector& originalOrigin);
	bool AdjustViewModelCamera(C_BasePlayer* player,
		const Vector& originalOrigin, const Vector& originalAngles,
		Vector& adjustedOrigin, Vector& adjustedAngles);

private:
	static bool IsFiniteVector(const Vector& value);
	void Sample(float now);

	bool m_hookAvailable = false;
	bool m_active = false;
	bool m_transitioning = false;
	float m_transitionStartTime = 0.0f;
	ViewModelCameraPose m_current{};
	ViewModelCameraPose m_start{};
	ViewModelCameraPose m_target{};
};

inline ViewModelCameraController ViewModelCameraMgr;

} // namespace F
