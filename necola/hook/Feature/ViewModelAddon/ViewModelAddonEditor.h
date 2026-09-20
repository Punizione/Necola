#pragma once

#include "ViewModelAddonManager.h"
#include "ViewModelAddonPreviewRenderer.h"

#include <cstddef>
#include <string>
#include <vector>

enum class ViewModelAddonEditorMode { View, Move, Rotate };
enum class ViewModelAddonEditorAxis { X, Y, Z };
enum class ViewModelAddonCatalogFilter { All, Static, Jiggle, Dynamic, Scope };

class ViewModelAddonEditorInput;

class ViewModelAddonEditor {
public:
	struct Rect {
		int left = 0;
		int top = 0;
		int right = 0;
		int bottom = 0;
		bool Contains(int x, int y) const {
			return x >= left && x < right && y >= top && y < bottom;
		}
	};

	bool Open(std::string& result);
	void Cancel(const char* reason = nullptr);
	bool Save(std::string& result);
	void Shutdown();
	void OnLevelShutdown();
	void Paint();
	bool HandleKeyEvent(int eventCode, int keyNum, const char* binding);
	bool IsActive() const { return m_active; }
	bool ShouldHideViewModel(int entityIndex) const {
		return m_active && entityIndex >= 0
			&& entityIndex == m_openViewModelEntityIndex;
	}
	const std::string& Status() const { return m_status; }

private:
	friend class ViewModelAddonEditorInput;

	struct BoneRecord {
		std::string name;
		std::string displayName;
		int parent = -1;
		int modelIndex = -1;
	};
	struct BoneMatch {
		int index = -1;
		int rank = 0;
		int distance = 0;
	};
	enum class Field {
		None,
		BoneQuery,
		PositionX,
		PositionY,
		PositionZ,
		AngleX,
		AngleY,
		AngleZ,
		Scale,
		CameraBackwardDistance
	};
	enum class Action {
		None,
		SelectObject,
		OpenCatalog,
		CloseCatalog,
		SelectCatalogFilter,
		SelectCatalog,
		RefreshCatalog,
		SelectMode,
		SelectAxis,
		SetViewPreset,
		FocusField,
		AdjustField,
		SelectBone,
		BeginBoneScroll,
		ToggleEnabled,
		DeleteSlot,
		ResetTransform,
		Cancel,
		Save
	};
	struct HitRegion {
		Rect rect;
		Action action = Action::None;
		int value = 0;
		Field field = Field::None;
	};

	void ResetSession();
	bool ResolveDraftSlots(std::vector<ViewModelAddonPreviewSlot>& slots,
		std::string& error) const;
	int CountResolvedScopeSlots(const std::vector<ViewModelAddonPreviewSlot>& slots) const;
	bool RefreshPreview(std::string& error);
	bool SessionMatches(CurrentViewModelAddonContext& context,
		std::string& error);
	void RebuildBoneMatches();
	void RebuildCatalogMatches();
	void ClampBoneScroll();
	void EnsureBoneHighlightVisible();
	void MarkDirtyAndRefresh();
	void Activate(const HitRegion& hit);
	void FocusField(Field field);
	bool CommitFocusedField();
	bool AppendFocusedCharacter(char character);
	bool EraseFocusedCharacter(bool forwardDelete);
	void NavigateFocusedList(int direction);
	void ActivateFocusedList();
	void Escape();
	bool PointerPressed(int button, int x, int y);
	void PointerDragged(int button, int deltaX, int deltaY);
	void PointerWheel(int delta, int x, int y);
	void PointerReleased(int button);
	void DrawWindow();
	void AddHit(const Rect& rect, Action action, int value = 0,
		Field field = Field::None);
	ViewModelAddonSlotConfig* SelectedSlot();
	const ViewModelAddonSlotConfig* SelectedSlot() const;
	bool SelectedSlotSupportsScale() const;
	bool SelectedSlotIsScope() const;
	float* SelectedFieldValue(Field field);
	static bool IsPositionField(Field field);
	static bool IsAngleField(Field field);
	static int FieldDecimalPlaces(Field field);

	bool m_active = false;
	bool m_dirty = false;
	bool m_catalogOpen = false;
	bool m_saveAvailable = false;
	bool m_previewViewFitted = false;
	int m_openViewModelEntityIndex = -1;
	CurrentViewModelAddonContext m_openContext;
	ViewModelAddonProfile m_draft;
	std::vector<BoneRecord> m_bones;
	std::vector<BoneMatch> m_boneMatches;
	std::vector<int> m_catalogMatches;
	std::vector<ViewModelAddonPreviewSlot> m_resolvedSlots;
	std::vector<HitRegion> m_hits;
	ViewModelAddonPreviewRenderer m_preview;
	ViewModelAddonPreviewTransform m_previewTransform;
	ViewModelAddonPreviewRect m_previewRect;
	ViewModelAddonEditorMode m_mode = ViewModelAddonEditorMode::View;
	ViewModelAddonEditorAxis m_axis = ViewModelAddonEditorAxis::X;
	ViewModelAddonCatalogFilter m_catalogFilter = ViewModelAddonCatalogFilter::All;
	Field m_focusedField = Field::None;
	int m_selectedObject = 0;
	int m_catalogHighlight = 0;
	int m_boneHighlight = 0;
	int m_boneScroll = 0;
	int m_boneVisibleRows = 0;
	float m_boneScrollDragPosition = 0.0f;
	int m_dragAction = 0;
	Rect m_catalogListRect;
	Rect m_boneListRect;
	Rect m_boneScrollbarThumb;
	std::string m_boneQuery;
	std::string m_editBuffer;
	std::string m_status;
	unsigned long m_font = 0;
};

namespace F { inline ViewModelAddonEditor ViewModelAddonEditorMgr; }
