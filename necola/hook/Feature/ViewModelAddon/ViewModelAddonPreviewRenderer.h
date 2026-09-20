#pragma once

#include "ViewModelAddonCatalog.h"
#include "ViewModelAddonConfig.h"

#include <memory>
#include <string>
#include <vector>

struct ViewModelAddonPreviewSlot {
	ViewModelAddonSlotConfig config;
	std::string displayName;
	std::string mdl;
	ViewModelAddonType type = ViewModelAddonType::Static;
	int parentBone = -1;
	bool valid = false;
	std::string error;
};

struct ViewModelAddonPreviewTransform {
	Vector assemblyPosition{};
	Vector assemblyAngles{};
	Vector cameraTarget{};
	Vector cameraAngles{0.0f, -90.0f, 0.0f};
	Vector cameraPan{};
	float cameraDistance = 64.0f;
	bool viewModelView = false;
};

struct ViewModelAddonPreviewRect {
	int left = 0;
	int top = 0;
	int right = 0;
	int bottom = 0;
};

enum class ViewModelAddonPreviewView {
	PositiveX,
	NegativeX,
	PositiveY,
	NegativeY,
	PositiveZ,
	NegativeZ,
	ViewModel
};

struct ViewModelAddonPreviewAxisDirection {
	float x = 0.0f;
	float y = 0.0f;
};

class ViewModelAddonPreviewRenderer {
public:
	ViewModelAddonPreviewRenderer();
	~ViewModelAddonPreviewRenderer();

	ViewModelAddonPreviewRenderer(const ViewModelAddonPreviewRenderer&) = delete;
	ViewModelAddonPreviewRenderer& operator=(const ViewModelAddonPreviewRenderer&) = delete;

	bool Open(const model_t* weaponModel, int skin, int body,
		int weaponSequence,
		std::vector<ViewModelAddonPreviewSlot>& slots, std::string& error);
	bool RebuildSlots(std::vector<ViewModelAddonPreviewSlot>& slots,
		std::string& error);
	bool FitView(ViewModelAddonPreviewTransform& transform,
		const ViewModelAddonPreviewRect& rect,
		ViewModelAddonPreviewView view = ViewModelAddonPreviewView::PositiveY) const;
	void Draw(const ViewModelAddonPreviewRect& rect,
		const ViewModelAddonPreviewTransform& transform);
	bool GetAxisDirections(ViewModelAddonPreviewAxisDirection (&directions)[3]) const;
	void Close();
	bool IsOpen() const;

private:
	struct Impl;
	std::unique_ptr<Impl> m_impl;
};
