#include "ViewModelAddonEditor.h"

#include "ViewModelAddonCatalog.h"
#include "ViewModelAddonEditorInput.h"
#include "ViewModelAddonFixedPose.h"
#include "ViewModelAddonModelAccess.h"
#include "ViewModelAttachmentBridge.h"
#include "../../Vars.h"
#include "../AdsSupport/AdsSupport.h"

#include <Windows.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <limits>
#include <iterator>

#include <spdlog/spdlog.h>

namespace {

constexpr int FONT_TALL = 18;
constexpr int ROW_HEIGHT = 25;
constexpr int MAX_VISIBLE_BONES = 9;
constexpr int MAX_VISIBLE_CATALOG = 13;

std::string LowerAscii(std::string value) {
	std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
		return static_cast<char>(std::tolower(c));
	});
	return value;
}

std::string FormatFloat(float value, int decimalPlaces) {
	char buffer[48]{};
	std::snprintf(buffer, sizeof(buffer), "%.*f", decimalPlaces, value);
	std::string result = buffer;
	while(result.size() > 1 && result.back() == '0') result.pop_back();
	if(!result.empty() && result.back() == '.') result.pop_back();
	return result;
}

bool ParseFiniteFloat(const std::string& text, float& value) {
	if(text.empty()) return false;
	errno = 0;
	char* end = nullptr;
	const float parsed = std::strtof(text.c_str(), &end);
	if(errno == ERANGE || !end || end == text.c_str() || *end != '\0'
			|| !std::isfinite(parsed)) return false;
	value = parsed;
	return true;
}

float NormalizeAngle(float angle) {
	angle = std::remainder(angle, 360.0f);
	return angle == -0.0f ? 0.0f : angle;
}

void DrawRect(const ViewModelAddonEditor::Rect& rect, const Color& color) {
	I::MatSystemSurface->DrawSetColor(color);
	I::MatSystemSurface->DrawFilledRect(rect.left, rect.top, rect.right, rect.bottom);
}

void DrawOutline(const ViewModelAddonEditor::Rect& rect, const Color& color) {
	I::MatSystemSurface->DrawSetColor(color);
	I::MatSystemSurface->DrawOutlinedRect(rect.left, rect.top, rect.right, rect.bottom);
}

void DrawLine(int x0, int y0, int x1, int y1, const Color& color) {
	I::MatSystemSurface->DrawSetColor(color);
	I::MatSystemSurface->DrawLine(x0, y0, x1, y1);
}

void DrawText(unsigned long font, const std::string& text, int x, int y,
		const Color& color) {
	if(!I::MatSystemSurface || !font) return;
	wchar_t wide[1024]{};
	const int converted = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1,
		wide, static_cast<int>(std::size(wide)));
	if(converted <= 0) return;
	I::MatSystemSurface->DrawSetTextFont(font);
	I::MatSystemSurface->DrawSetTextColor(color);
	I::MatSystemSurface->DrawSetTextPos(x, y);
	I::MatSystemSurface->DrawPrintText(wide, static_cast<int>(std::wcslen(wide)));
}

bool IsReadyEditorEntry(const ViewModelAddonCatalogEntry& entry) {
	return entry.catalogLoadable && entry.status == ViewModelAddonCatalogStatus::Ready
		&& IsSupportedViewModelAddonType(entry.type);
}

bool IsValveBipedBoneName(const std::string& name) {
	constexpr char prefix[] = "valvebiped";
	if(name.size() < sizeof(prefix) - 1) return false;
	for(std::size_t index = 0; index < sizeof(prefix) - 1; ++index) {
		const unsigned char character = static_cast<unsigned char>(name[index]);
		if(static_cast<char>(std::tolower(character)) != prefix[index]) return false;
	}
	return true;
}

} // namespace

bool ViewModelAddonEditor::IsPositionField(Field field) {
	return field == Field::PositionX || field == Field::PositionY
		|| field == Field::PositionZ;
}

bool ViewModelAddonEditor::IsAngleField(Field field) {
	return field == Field::AngleX || field == Field::AngleY
		|| field == Field::AngleZ;
}

int ViewModelAddonEditor::FieldDecimalPlaces(Field field) {
	if(IsPositionField(field)) return ViewModelAddonConfig::POSITION_DECIMAL_PLACES;
	if(field == Field::Scale) return ViewModelAddonConfig::SCALE_DECIMAL_PLACES;
	if(field == Field::CameraBackwardDistance)
		return ViewModelAddonConfig::CAMERA_DISTANCE_DECIMAL_PLACES;
	return 3;
}

void ViewModelAddonEditor::ResetSession() {
	F::ViewModelAddonEditorInputMgr.EndSession();
	m_preview.Close();
	m_active = false;
	m_dirty = false;
	m_catalogOpen = false;
	m_saveAvailable = false;
	m_previewViewFitted = false;
	m_openViewModelEntityIndex = -1;
	m_openContext = {};
	m_draft = {};
	m_bones.clear();
	m_boneMatches.clear();
	m_catalogMatches.clear();
	m_resolvedSlots.clear();
	m_hits.clear();
	m_previewTransform = {};
	m_previewRect = {};
	m_mode = ViewModelAddonEditorMode::View;
	m_axis = ViewModelAddonEditorAxis::X;
	m_catalogFilter = ViewModelAddonCatalogFilter::All;
	m_focusedField = Field::None;
	m_selectedObject = 0;
	m_catalogHighlight = 0;
	m_boneHighlight = 0;
	m_boneScroll = 0;
	m_boneVisibleRows = 0;
	m_boneScrollDragPosition = 0.0f;
	m_dragAction = 0;
	m_catalogListRect = {};
	m_boneListRect = {};
	m_boneScrollbarThumb = {};
	m_boneQuery.clear();
	m_editBuffer.clear();
}

bool ViewModelAddonEditor::ResolveDraftSlots(
		std::vector<ViewModelAddonPreviewSlot>& slots, std::string& error) const {
	slots.clear();
	error.clear();
	slots.reserve(m_draft.slots.size());
	for(const auto& config : m_draft.slots) {
		ViewModelAddonPreviewSlot slot;
		slot.config = config;
		const ViewModelAddonCatalogEntry* entry = nullptr;
		for(const auto& candidate : F::ViewModelAddonCatalogMgr.Entries()) {
			if(candidate.id == config.addonId) {
				entry = &candidate;
				break;
			}
		}
		if(!entry) {
			slot.displayName = config.addonId;
			slot.error = "catalog entry is unavailable";
		} else {
			slot.displayName = entry->name;
			slot.mdl = entry->mdl;
			slot.type = entry->type;
			if(slot.type == ViewModelAddonType::Jiggle) slot.config.scale = 1.0f;
			if(!ViewModelAddonTypeAllowedForWeapon(m_openContext.weaponId, entry->type)) {
				slot.error = "this addon type is not supported by the current weapon";
				if(error.empty()) error = slot.error;
			} else if(!IsReadyEditorEntry(*entry)) {
				slot.error = entry->detail.empty() ? "catalog entry is not ready" : entry->detail;
			} else if(config.addonMdlSha256 != "sha256:" + entry->mdlSha256) {
				slot.error = "catalog model hash no longer matches the saved slot";
			} else if(ViewModelAddonAdvancesAnimation(entry->type)
					&& !F::ViewModelAttachmentEntityBridge.Available()) {
				slot.error = "animated addon runtime entity bridge is unavailable";
			}
		}
		for(const auto& bone : m_bones) {
			const bool matched = !config.parentBone.empty()
				? bone.name == config.parentBone
				: bone.modelIndex == config.parentIndex;
			if(!matched) continue;
			slot.parentBone = bone.modelIndex;
			break;
		}
		if(slot.error.empty() && slot.parentBone < 0)
			slot.error = "select a valid parent bone";
		if(slot.error.empty() && (!std::isfinite(slot.config.scale)
				|| slot.config.scale < ViewModelAddonConfig::MIN_SCALE
				|| slot.config.scale > ViewModelAddonConfig::MAX_SCALE))
			slot.error = "scale must be between 0.01 and 4.0";
		slot.valid = slot.error.empty();
		if(config.enabled && !slot.valid && error.empty()) error = slot.error;
		slots.push_back(std::move(slot));
	}
	return error.empty();
}

bool ViewModelAddonEditor::RefreshPreview(std::string& error) {
	std::vector<ViewModelAddonPreviewSlot> resolved;
	ResolveDraftSlots(resolved, error);
	if(m_preview.IsOpen()) {
		std::string previewError;
		if(!m_preview.RebuildSlots(resolved, previewError)) {
			if(error.empty()) error = previewError;
			m_resolvedSlots = std::move(resolved);
			m_saveAvailable = false;
			return false;
		}
		if(error.empty()) error = previewError;
	}
	const bool valid = std::none_of(resolved.begin(), resolved.end(), [](const auto& slot) {
		return slot.config.enabled && !slot.valid;
	});
	m_resolvedSlots = std::move(resolved);
	m_saveAvailable = valid;
	return true;
}

int ViewModelAddonEditor::CountResolvedScopeSlots(
		const std::vector<ViewModelAddonPreviewSlot>& slots) const {
	int count = 0;
	for(const auto& slot : slots) {
		if(!ViewModelAddonIsScope(slot.type)) continue;
		const auto* entry = F::ViewModelAddonCatalogMgr.FindReadyById(slot.config.addonId);
		if(entry && entry->type == ViewModelAddonType::Scope
				&& slot.config.addonMdlSha256 == "sha256:" + entry->mdlSha256) ++count;
	}
	return count;
}

bool ViewModelAddonEditor::Open(std::string& result) {
	result.clear();
	if(m_active) {
		result = "ViewModel addon editor is already open";
		return true;
	}
	ResetSession();
	CurrentViewModelAddonContext context;
	if(!F::ViewModelAddonMgr.ResolveCurrentContext(context, result)) return false;
	studiohdr_t* header = I::ModelInfo->GetStudiomodel(context.model);
	if(!header || header->numbones <= 0) {
		result = "the current ViewModel has no usable bone table";
		return false;
	}
	const char* previewSequenceSource = nullptr;
	const int previewSequence =
		ViewModelAddonFixedPoseResolver::ResolvePreviewIdleSequence(
			context.viewModel, header, &previewSequenceSource);
	if(previewSequence < 0) {
		result = "the current ViewModel has no engine-resolvable idle preview sequence";
		return false;
	}
	if(G::Vars.viewModelAddonLog) {
		spdlog::info("[ViewModelAddonEditor] preview idle resolved model='{}' "
			"sequence={} source={} rawNumLocalSeq={}",
			context.visibleModel, previewSequence,
			previewSequenceSource ? previewSequenceSource : "unknown",
			header->numlocalseq);
	}
	if(F::ViewModelAddonCatalogMgr.Entries().empty())
		F::ViewModelAddonCatalogMgr.Refresh(false);

	m_openContext = context;
	m_openViewModelEntityIndex = context.viewModel->entindex();
	if(const auto* existing = F::ViewModelAddonConfigMgr.Find(
			context.weaponId, context.viewModelAssetId)) {
		m_draft = *existing;
	} else {
		m_draft.weaponId = context.weaponId;
		m_draft.viewModelAssetId = context.viewModelAssetId;
		m_draft.sourceModel = context.sourceModel;
	}
	m_bones.reserve(static_cast<std::size_t>(header->numbones));
	int indexOnlyBoneNames = 0;
	int rejectedBoneRecords = 0;
	for(int index = 0; index < header->numbones; ++index) {
		const mstudiobone_t* bone =
			ViewModelAddonModelAccess::GetUsableBoneRecord(header, index);
		if(!bone) {
			++rejectedBoneRecords;
			continue;
		}
		std::string boneName;
		const bool hasPersistableName = ViewModelAddonModelAccess::CopyUsableBoneName(
			header, index, boneName);
		std::string displayName = hasPersistableName
			? boneName : "骨骼索引 " + std::to_string(index);
		if(!hasPersistableName) ++indexOnlyBoneNames;
		m_bones.push_back({std::move(boneName), std::move(displayName),
			bone->parent, index});
	}
	if(m_bones.empty()) {
		result = "the current ViewModel has no readable bone records";
		ResetSession();
		return false;
	}
	if((indexOnlyBoneNames > 0 || rejectedBoneRecords > 0)
			&& G::Vars.viewModelAddonLog) {
		spdlog::warn("[ViewModelAddonEditor] model '{}' exposes {} index-only bone(s); "
			"{} unreadable record(s) were omitted",
			context.visibleModel, indexOnlyBoneNames, rejectedBoneRecords);
	}
	RebuildBoneMatches();
	RebuildCatalogMatches();
	std::string validationError;
	ResolveDraftSlots(m_resolvedSlots, validationError);
	if(!m_preview.Open(context.model, context.skin, context.body,
			previewSequence, m_resolvedSlots, result)) {
		ResetSession();
		return false;
	}
	if(validationError.empty()) validationError = result;
	m_saveAvailable = std::none_of(m_resolvedSlots.begin(), m_resolvedSlots.end(),
		[](const auto& slot) { return slot.config.enabled && !slot.valid; });
	F::AdsMgr.ForceExitADS();
	m_active = true;
	F::ViewModelAddonEditorInputMgr.BeginSession();
	m_status = validationError.empty()
		? "编辑器已打开；武器预览固定为 Idle Activity 的首个序列"
		: "草稿包含需要处理的槽位：" + validationError;
	result = m_status;
	return true;
}

bool ViewModelAddonEditor::SessionMatches(
		CurrentViewModelAddonContext& context, std::string& error) {
	if(!F::ViewModelAddonMgr.ResolveCurrentContext(context, error)) return false;
	if(context.weaponId != m_openContext.weaponId
			|| context.model != m_openContext.model
			|| context.visibleModel != m_openContext.visibleModel
			|| context.viewModelAssetId != m_openContext.viewModelAssetId) {
		error = "weapon or ViewModel changed";
		return false;
	}
	return true;
}

bool ViewModelAddonEditor::Save(std::string& result) {
	result.clear();
	if(!m_active) {
		result = "editor is not active";
		return false;
	}
	if(!CommitFocusedField()) {
		result = m_status;
		return false;
	}
	CurrentViewModelAddonContext current;
	if(!SessionMatches(current, result)) {
		Cancel(result.c_str());
		return false;
	}
	F::ViewModelAddonCatalogMgr.Refresh(false);
	std::vector<ViewModelAddonPreviewSlot> checked;
	ResolveDraftSlots(checked, result);
	result.clear();
	ViewModelAddonProfile saveDraft = m_draft;
	saveDraft.slots.clear();
	std::vector<ViewModelAddonPreviewSlot> validSlots;
	validSlots.reserve(checked.size());
	std::size_t excludedSlots = 0;
	for(auto& slot : checked) {
		if(!slot.valid) {
			++excludedSlots;
			continue;
		}
		if(slot.type == ViewModelAddonType::Jiggle) slot.config.scale = 1.0f;
		if(!ViewModelAddonIsScope(slot.type))
			slot.config.cameraBackwardDistance = 0.0f;
		saveDraft.slots.push_back(slot.config);
		validSlots.push_back(std::move(slot));
	}
	checked = std::move(validSlots);
	if(CountResolvedScopeSlots(checked) > 1) {
		result = "每个 ViewModel 只能配置一个瞄准镜挂件";
	}
	std::string previewError;
	if(m_preview.IsOpen() && !m_preview.RebuildSlots(checked, previewError)) {
		if(result.empty()) result = previewError;
	}
	if(result.empty()) result = previewError;
	if(!result.empty()) {
		m_resolvedSlots = std::move(checked);
		m_saveAvailable = false;
		m_status = "无法保存：" + result;
		result = m_status;
		return false;
	}
	const bool committed = saveDraft.slots.empty()
		? F::ViewModelAddonConfigMgr.CommitProfileRemoval(
			m_openContext.weaponId, m_openContext.viewModelAssetId)
		: F::ViewModelAddonConfigMgr.CommitProfile(std::move(saveDraft));
	if(!committed) {
		m_status = "保存失败：" + F::ViewModelAddonConfigMgr.LastError();
		result = m_status;
		return false;
	}
	F::ViewModelAddonMgr.ReloadFromCurrentCatalog();
	result = "ViewModel 挂件配置已保存";
	if(excludedSlots > 0)
		result += "，已排除 " + std::to_string(excludedSlots) + " 个无效挂件";
	m_status = result;
	ResetSession();
	return true;
}

void ViewModelAddonEditor::Cancel(const char* reason) {
	if(!m_active && !m_preview.IsOpen()) return;
	const std::string finalStatus = reason && reason[0]
		? std::string("编辑器已取消：") + reason : "编辑器已取消，未保存草稿";
	ResetSession();
	m_status = finalStatus;
}

void ViewModelAddonEditor::Shutdown() {
	Cancel("DLL shutdown");
	F::ViewModelAddonEditorInputMgr.ForceGameplayCursorRestore();
}

void ViewModelAddonEditor::OnLevelShutdown() {
	Cancel("level shutdown");
	F::ViewModelAddonEditorInputMgr.ForceGameplayCursorRestore();
}

void ViewModelAddonEditor::Paint() {
	if(!m_active) return;
	CurrentViewModelAddonContext current;
	std::string error;
	if(!SessionMatches(current, error)) {
		Cancel(error.c_str());
		return;
	}
	F::ViewModelAddonEditorInputMgr.UpdatePointer(*this);
	DrawWindow();
}

bool ViewModelAddonEditor::HandleKeyEvent(
		int eventCode, int keyNum, const char* binding) {
	return m_active && F::ViewModelAddonEditorInputMgr.HandleKeyEvent(
		*this, eventCode, keyNum, binding);
}

void ViewModelAddonEditor::RebuildBoneMatches() {
	m_boneMatches.clear();
	const std::string query = LowerAscii(m_boneQuery);
	for(std::size_t index = 0; index < m_bones.size(); ++index) {
		const std::string candidate = LowerAscii(m_bones[index].displayName);
		BoneMatch match;
		match.index = static_cast<int>(index);
		if(query.empty() || candidate == query) {
			match.rank = 0;
			match.distance = query.empty() ? static_cast<int>(index) : 0;
		} else if(candidate.rfind(query, 0) == 0) {
			match.rank = 1;
			match.distance = static_cast<int>(candidate.size() - query.size());
		} else if(const auto found = candidate.find(query); found != std::string::npos) {
			match.rank = 2;
			match.distance = static_cast<int>(found);
		} else {
			std::size_t cursor = 0;
			int first = -1;
			int last = -1;
			for(std::size_t position = 0; position < candidate.size() && cursor < query.size(); ++position) {
				if(candidate[position] != query[cursor]) continue;
				if(first < 0) first = static_cast<int>(position);
				last = static_cast<int>(position);
				++cursor;
			}
			if(cursor != query.size()) continue;
			match.rank = 3;
			match.distance = first < 0 ? 0 : last - first + 1 - static_cast<int>(query.size());
		}
		m_boneMatches.push_back(match);
	}
	const bool emptyQuery = query.empty();
	std::stable_sort(m_boneMatches.begin(), m_boneMatches.end(),
		[this, emptyQuery](const BoneMatch& left, const BoneMatch& right) {
			if(emptyQuery) {
				const bool leftValve = IsValveBipedBoneName(
					m_bones[static_cast<std::size_t>(left.index)].name);
				const bool rightValve = IsValveBipedBoneName(
					m_bones[static_cast<std::size_t>(right.index)].name);
				if(leftValve != rightValve) return !leftValve;
			}
			if(left.rank != right.rank) return left.rank < right.rank;
			if(left.distance != right.distance) return left.distance < right.distance;
			return left.index < right.index;
		});
	m_boneHighlight = 0;
	m_boneScroll = 0;
}

void ViewModelAddonEditor::RebuildCatalogMatches() {
	m_catalogMatches.clear();
	const auto& entries = F::ViewModelAddonCatalogMgr.Entries();
	for(std::size_t index = 0; index < entries.size(); ++index) {
		const auto type = entries[index].type;
		if(m_catalogFilter == ViewModelAddonCatalogFilter::Static
				&& type != ViewModelAddonType::Static) continue;
		if(m_catalogFilter == ViewModelAddonCatalogFilter::Jiggle
				&& type != ViewModelAddonType::Jiggle) continue;
		if(m_catalogFilter == ViewModelAddonCatalogFilter::Dynamic
				&& type != ViewModelAddonType::Dynamic) continue;
		if(m_catalogFilter == ViewModelAddonCatalogFilter::Scope
				&& type != ViewModelAddonType::Scope) continue;
		m_catalogMatches.push_back(static_cast<int>(index));
	}
	m_catalogHighlight = std::clamp(m_catalogHighlight, 0,
		m_catalogMatches.empty() ? 0 : static_cast<int>(m_catalogMatches.size()) - 1);
}

void ViewModelAddonEditor::ClampBoneScroll() {
	const int visible = (std::max)(1, m_boneVisibleRows);
	const int maximum = (std::max)(0,
		static_cast<int>(m_boneMatches.size()) - visible);
	m_boneScroll = std::clamp(m_boneScroll, 0, maximum);
}

void ViewModelAddonEditor::EnsureBoneHighlightVisible() {
	if(m_boneMatches.empty()) {
		m_boneHighlight = 0;
		m_boneScroll = 0;
		return;
	}
	m_boneHighlight = std::clamp(m_boneHighlight, 0,
		static_cast<int>(m_boneMatches.size()) - 1);
	const int visible = (std::max)(1, m_boneVisibleRows);
	if(m_boneHighlight < m_boneScroll) m_boneScroll = m_boneHighlight;
	if(m_boneHighlight >= m_boneScroll + visible)
		m_boneScroll = m_boneHighlight - visible + 1;
	ClampBoneScroll();
}

ViewModelAddonSlotConfig* ViewModelAddonEditor::SelectedSlot() {
	const int slot = m_selectedObject - 1;
	return slot >= 0 && slot < static_cast<int>(m_draft.slots.size())
		? &m_draft.slots[static_cast<std::size_t>(slot)] : nullptr;
}

const ViewModelAddonSlotConfig* ViewModelAddonEditor::SelectedSlot() const {
	const int slot = m_selectedObject - 1;
	return slot >= 0 && slot < static_cast<int>(m_draft.slots.size())
		? &m_draft.slots[static_cast<std::size_t>(slot)] : nullptr;
}

bool ViewModelAddonEditor::SelectedSlotSupportsScale() const {
	const int slot = m_selectedObject - 1;
	if(slot < 0 || slot >= static_cast<int>(m_resolvedSlots.size())) return false;
	const auto type = m_resolvedSlots[static_cast<std::size_t>(slot)].type;
	return ViewModelAddonSupportsScale(type);
}

bool ViewModelAddonEditor::SelectedSlotIsScope() const {
	const int slot = m_selectedObject - 1;
	if(slot < 0 || slot >= static_cast<int>(m_resolvedSlots.size())) return false;
	return ViewModelAddonIsScope(
		m_resolvedSlots[static_cast<std::size_t>(slot)].type);
}

float* ViewModelAddonEditor::SelectedFieldValue(Field field) {
	ViewModelAddonSlotConfig* slot = SelectedSlot();
	Vector* position = slot ? &slot->localPosition : &m_previewTransform.assemblyPosition;
	Vector* angles = slot ? &slot->localAngles : &m_previewTransform.assemblyAngles;
	switch(field) {
		case Field::PositionX: return &position->x;
		case Field::PositionY: return &position->y;
		case Field::PositionZ: return &position->z;
		case Field::AngleX: return &angles->x;
		case Field::AngleY: return &angles->y;
		case Field::AngleZ: return &angles->z;
		case Field::Scale: return slot && SelectedSlotSupportsScale()
			? &slot->scale : nullptr;
		case Field::CameraBackwardDistance:
			return slot && SelectedSlotIsScope()
				? &slot->cameraBackwardDistance : nullptr;
		default: return nullptr;
	}
}

void ViewModelAddonEditor::MarkDirtyAndRefresh() {
	if(SelectedSlot()) m_dirty = true;
	std::string error;
	RefreshPreview(error);
	if(!error.empty()) m_status = error;
}

void ViewModelAddonEditor::FocusField(Field field) {
	if(m_focusedField != Field::None && !CommitFocusedField()) return;
	m_focusedField = field;
	if(field == Field::BoneQuery) m_editBuffer = m_boneQuery;
	else if(float* value = SelectedFieldValue(field))
		m_editBuffer = FormatFloat(*value, FieldDecimalPlaces(field));
	else {
		m_focusedField = Field::None;
		m_editBuffer.clear();
	}
}

bool ViewModelAddonEditor::CommitFocusedField() {
	if(m_focusedField == Field::None) return true;
	if(m_focusedField == Field::BoneQuery) {
		m_boneQuery = m_editBuffer;
		RebuildBoneMatches();
		m_focusedField = Field::None;
		return true;
	}
	float value = 0.0f;
	if(!ParseFiniteFloat(m_editBuffer, value)) {
		m_status = "数值字段必须是有限小数";
		return false;
	}
	if(m_focusedField == Field::Scale
			&& (value < ViewModelAddonConfig::MIN_SCALE
				|| value > ViewModelAddonConfig::MAX_SCALE)) {
		m_status = "缩放范围必须为 0.01 到 4.0";
		return false;
	}
	if(m_focusedField == Field::CameraBackwardDistance
			&& (value < ViewModelAddonConfig::MIN_CAMERA_BACKWARD_DISTANCE
				|| value > ViewModelAddonConfig::MAX_CAMERA_BACKWARD_DISTANCE)) {
		m_status = "镜头后移距离范围必须为 0 到 64";
		return false;
	}
	if(IsPositionField(m_focusedField))
		value = ViewModelAddonConfig::QuantizePositionComponent(value);
	else if(IsAngleField(m_focusedField)) value = NormalizeAngle(value);
	else if(m_focusedField == Field::Scale)
		value = ViewModelAddonConfig::QuantizeScale(value);
	else if(m_focusedField == Field::CameraBackwardDistance)
		value = ViewModelAddonConfig::QuantizeCameraBackwardDistance(value);
	const Field committedField = m_focusedField;
	float* target = SelectedFieldValue(m_focusedField);
	if(!target) {
		m_focusedField = Field::None;
		return true;
	}
	*target = value;
	m_focusedField = Field::None;
	if(committedField == Field::CameraBackwardDistance) {
		m_dirty = true;
		return true;
	}
	MarkDirtyAndRefresh();
	return true;
}

bool ViewModelAddonEditor::AppendFocusedCharacter(char character) {
	if(m_focusedField == Field::None || m_editBuffer.size() >= 127) return false;
	if(m_focusedField != Field::BoneQuery) {
		const bool numeric = (character >= '0' && character <= '9')
			|| character == '.' || character == '-';
		if(!numeric) return false;
	}
	m_editBuffer.push_back(character);
	if(m_focusedField == Field::BoneQuery) {
		m_boneQuery = m_editBuffer;
		RebuildBoneMatches();
	}
	return true;
}

bool ViewModelAddonEditor::EraseFocusedCharacter(bool forwardDelete) {
	if(m_focusedField == Field::None) return false;
	if(forwardDelete) m_editBuffer.clear();
	else if(!m_editBuffer.empty()) m_editBuffer.pop_back();
	if(m_focusedField == Field::BoneQuery) {
		m_boneQuery = m_editBuffer;
		RebuildBoneMatches();
	}
	return true;
}

void ViewModelAddonEditor::NavigateFocusedList(int direction) {
	if(m_catalogOpen) {
		const int count = static_cast<int>(m_catalogMatches.size());
		if(count > 0) m_catalogHighlight = std::clamp(m_catalogHighlight + direction, 0, count - 1);
		return;
	}
	if(m_focusedField == Field::BoneQuery && !m_boneMatches.empty()) {
		m_boneHighlight = std::clamp(m_boneHighlight + direction, 0,
			static_cast<int>(m_boneMatches.size()) - 1);
		EnsureBoneHighlightVisible();
	}
}

void ViewModelAddonEditor::ActivateFocusedList() {
	if(m_catalogOpen) {
		if(!m_catalogMatches.empty()) {
			Activate({{}, Action::SelectCatalog,
				m_catalogMatches[static_cast<std::size_t>(m_catalogHighlight)], Field::None});
		}
		return;
	}
	if(m_focusedField == Field::BoneQuery && !m_boneMatches.empty())
		Activate({{}, Action::SelectBone, m_boneMatches[static_cast<std::size_t>(m_boneHighlight)].index,
			Field::None});
	else CommitFocusedField();
}

void ViewModelAddonEditor::Escape() {
	if(m_focusedField != Field::None) {
		m_focusedField = Field::None;
		m_editBuffer.clear();
		return;
	}
	if(m_catalogOpen) {
		m_catalogOpen = false;
		return;
	}
	Cancel();
}

void ViewModelAddonEditor::AddHit(const Rect& rect, Action action, int value, Field field) {
	m_hits.push_back({rect, action, value, field});
}

void ViewModelAddonEditor::Activate(const HitRegion& hit) {
	if(hit.action != Action::FocusField && hit.action != Action::BeginBoneScroll
			&& m_focusedField != Field::None
			&& !CommitFocusedField()) return;
	switch(hit.action) {
		case Action::SelectObject:
			m_selectedObject = std::clamp(hit.value, 0, static_cast<int>(m_draft.slots.size()));
			m_boneQuery.clear();
			RebuildBoneMatches();
			if(m_selectedObject > 0
					&& m_selectedObject <= static_cast<int>(m_resolvedSlots.size())) {
				const auto& resolved = m_resolvedSlots[
					static_cast<std::size_t>(m_selectedObject - 1)];
				if(!resolved.valid) m_status = "槽位不可用：" + resolved.error;
			}
			break;
		case Action::OpenCatalog:
			m_catalogOpen = true;
			m_catalogHighlight = 0;
			RebuildCatalogMatches();
			break;
		case Action::CloseCatalog:
			m_catalogOpen = false;
			break;
		case Action::SelectCatalogFilter:
			m_catalogFilter = static_cast<ViewModelAddonCatalogFilter>(hit.value);
			m_catalogHighlight = 0;
			RebuildCatalogMatches();
			break;
		case Action::SelectCatalog: {
			const auto& entries = F::ViewModelAddonCatalogMgr.Entries();
			if(hit.value < 0 || hit.value >= static_cast<int>(entries.size())) break;
			const auto& entry = entries[static_cast<std::size_t>(hit.value)];
			if(!IsReadyEditorEntry(entry)) {
				m_status = entry.detail.empty() ? "该挂件当前不可用" : entry.detail;
				break;
			}
			if(!ViewModelAddonTypeAllowedForWeapon(m_openContext.weaponId, entry.type)) {
				m_status = "当前武器不支持该挂件类型";
				break;
			}
			if(m_draft.slots.size() >= ViewModelAddonConfig::MAX_SLOTS_PER_PROFILE) {
				m_status = "当前配置已达到 8 个挂件槽位上限";
				break;
			}
			if(ViewModelAddonIsScope(entry.type)) {
				std::vector<ViewModelAddonPreviewSlot> resolved;
				std::string ignoredError;
				ResolveDraftSlots(resolved, ignoredError);
				if(CountResolvedScopeSlots(resolved) > 0) {
					m_status = "每个 ViewModel 只能配置一个瞄准镜挂件";
					break;
				}
			}
			ViewModelAddonSlotConfig slot;
			slot.addonId = entry.id;
			slot.addonMdlSha256 = "sha256:" + entry.mdlSha256;
			slot.localAngles = DefaultViewModelAddonLocalAngles();
			slot.scale = 1.0f;
			slot.enabled = true;
			m_draft.slots.push_back(std::move(slot));
			m_selectedObject = static_cast<int>(m_draft.slots.size());
			m_catalogOpen = false;
			m_dirty = true;
			MarkDirtyAndRefresh();
			m_status = "挂件已加入草稿，请选择父骨骼";
			break;
		}
		case Action::RefreshCatalog:
			F::ViewModelAddonCatalogMgr.Refresh(true);
			RebuildCatalogMatches();
			{
				std::string error;
				RefreshPreview(error);
				m_status = error.empty() ? "挂件目录已刷新" : "目录刷新后存在问题：" + error;
			}
			break;
		case Action::SelectMode:
			m_mode = static_cast<ViewModelAddonEditorMode>(hit.value);
			break;
		case Action::SelectAxis:
			m_axis = static_cast<ViewModelAddonEditorAxis>(hit.value);
			break;
		case Action::SetViewPreset:
			if(hit.value >= static_cast<int>(ViewModelAddonPreviewView::PositiveX)
					&& hit.value <= static_cast<int>(ViewModelAddonPreviewView::ViewModel)) {
				m_previewViewFitted = m_preview.FitView(m_previewTransform,
					m_previewRect, static_cast<ViewModelAddonPreviewView>(hit.value));
				if(!m_previewViewFitted) m_status = hit.value
					== static_cast<int>(ViewModelAddonPreviewView::ViewModel)
					? "无法按当前固定姿态校准 ViewModel 视角"
					: "无法按当前模型边界调整快捷视图";
			}
			break;
		case Action::FocusField:
			FocusField(hit.field);
			break;
		case Action::AdjustField:
			if(float* target = SelectedFieldValue(hit.field)) {
				const float direction = hit.value < 0 ? -1.0f : 1.0f;
				if(IsPositionField(hit.field)) {
					*target = ViewModelAddonConfig::QuantizePositionComponent(
						*target + direction);
				} else if(IsAngleField(hit.field)) {
					*target = NormalizeAngle(*target + direction * 10.0f);
				} else if(hit.field == Field::Scale) {
					*target = ViewModelAddonConfig::QuantizeScale(std::clamp(
						*target + direction * 0.2f,
						ViewModelAddonConfig::MIN_SCALE,
						ViewModelAddonConfig::MAX_SCALE));
				} else if(hit.field == Field::CameraBackwardDistance) {
					*target = ViewModelAddonConfig::QuantizeCameraBackwardDistance(
						std::clamp(*target + direction * 0.1f,
							ViewModelAddonConfig::MIN_CAMERA_BACKWARD_DISTANCE,
							ViewModelAddonConfig::MAX_CAMERA_BACKWARD_DISTANCE));
				}
				if(hit.field == Field::CameraBackwardDistance) m_dirty = true;
				else MarkDirtyAndRefresh();
			}
			break;
		case Action::SelectBone:
			if(auto* slot = SelectedSlot(); hit.value >= 0
					&& hit.value < static_cast<int>(m_bones.size())) {
				const auto& bone = m_bones[static_cast<std::size_t>(hit.value)];
				slot->parentBone = bone.name;
				slot->parentIndex = bone.modelIndex;
				for(std::size_t matchIndex = 0; matchIndex < m_boneMatches.size(); ++matchIndex) {
					if(m_boneMatches[matchIndex].index == hit.value) {
						m_boneHighlight = static_cast<int>(matchIndex);
						break;
					}
				}
				EnsureBoneHighlightVisible();
				m_dirty = true;
				MarkDirtyAndRefresh();
				m_status = "父骨骼已更新";
			}
			break;
		case Action::BeginBoneScroll:
			m_dragAction = 3;
			m_boneScrollDragPosition = static_cast<float>(m_boneScroll);
			break;
		case Action::ToggleEnabled:
			if(auto* slot = SelectedSlot()) {
				slot->enabled = !slot->enabled;
				m_dirty = true;
				MarkDirtyAndRefresh();
			}
			break;
		case Action::DeleteSlot: {
			const int index = m_selectedObject - 1;
			if(index >= 0 && index < static_cast<int>(m_draft.slots.size())) {
				m_draft.slots.erase(m_draft.slots.begin() + index);
				m_selectedObject = std::clamp(index, 0, static_cast<int>(m_draft.slots.size()));
				m_dirty = true;
				MarkDirtyAndRefresh();
			}
			break;
		}
		case Action::ResetTransform:
			if(auto* slot = SelectedSlot()) {
				const Vector defaultAngles = DefaultViewModelAddonLocalAngles();
				const bool previewTransformChanged =
					slot->localPosition.x != 0.0f
					|| slot->localPosition.y != 0.0f
					|| slot->localPosition.z != 0.0f
					|| slot->localAngles.x != defaultAngles.x
					|| slot->localAngles.y != defaultAngles.y
					|| slot->localAngles.z != defaultAngles.z
					|| slot->scale != 1.0f;
				slot->localPosition = Vector{};
				slot->localAngles = defaultAngles;
				slot->scale = 1.0f;
				slot->cameraBackwardDistance = 0.0f;
				m_dirty = true;
				if(previewTransformChanged) MarkDirtyAndRefresh();
			} else {
				m_previewTransform.assemblyPosition = Vector{};
				m_previewTransform.assemblyAngles = Vector{};
			}
			break;
		case Action::Cancel:
			Cancel();
			break;
		case Action::Save: {
			std::string result;
			Save(result);
			break;
		}
		default:
			break;
	}
}

bool ViewModelAddonEditor::PointerPressed(int button, int x, int y) {
	for(auto found = m_hits.rbegin(); found != m_hits.rend(); ++found) {
		if(!found->rect.Contains(x, y)) continue;
		Activate(*found);
		return true;
	}
	if(x >= m_previewRect.left && x < m_previewRect.right
			&& y >= m_previewRect.top && y < m_previewRect.bottom) {
		m_dragAction = button == 1 ? 2 : 1;
		return true;
	}
	return true;
}

void ViewModelAddonEditor::PointerDragged(int button, int deltaX, int deltaY) {
	if(m_dragAction == 3) {
		if(button != 0 || m_boneVisibleRows <= 0 || m_boneMatches.empty()) return;
		const int maximum = (std::max)(0,
			static_cast<int>(m_boneMatches.size()) - m_boneVisibleRows);
		const int trackHeight = m_boneListRect.bottom - m_boneListRect.top;
		const int thumbHeight = m_boneScrollbarThumb.bottom - m_boneScrollbarThumb.top;
		const int travel = (std::max)(1, trackHeight - thumbHeight);
		if(maximum > 0) {
			m_boneScrollDragPosition += static_cast<float>(deltaY * maximum) / travel;
			m_boneScroll = static_cast<int>(std::lround(m_boneScrollDragPosition));
			ClampBoneScroll();
			m_boneScrollDragPosition = std::clamp(m_boneScrollDragPosition,
				0.0f, static_cast<float>(maximum));
		}
		return;
	}
	if(!m_dragAction || (button == 1 ? 2 : 1) != m_dragAction) return;
	if(m_mode == ViewModelAddonEditorMode::View) {
		if(button == 0) {
			m_previewTransform.cameraAngles.y = NormalizeAngle(
				m_previewTransform.cameraAngles.y - deltaX * 0.3f);
			m_previewTransform.cameraAngles.x = std::clamp(
				m_previewTransform.cameraAngles.x - deltaY * 0.3f, -89.0f, 89.0f);
		} else {
			// Keep right-drag translation in camera space. It must not rotate or
			// reverse when the user orbits around the weapon.
			m_previewTransform.cameraPan.x += deltaX * 0.04f;
			m_previewTransform.cameraPan.y -= deltaY * 0.04f;
		}
		return;
	}
	float* target = nullptr;
	if(m_mode == ViewModelAddonEditorMode::Move) {
		target = SelectedFieldValue(m_axis == ViewModelAddonEditorAxis::X ? Field::PositionX
			: m_axis == ViewModelAddonEditorAxis::Y ? Field::PositionY : Field::PositionZ);
	} else {
		target = SelectedFieldValue(m_axis == ViewModelAddonEditorAxis::X ? Field::AngleX
			: m_axis == ViewModelAddonEditorAxis::Y ? Field::AngleY : Field::AngleZ);
	}
	if(!target) return;
	*target += (deltaX - deltaY) * (m_mode == ViewModelAddonEditorMode::Move ? 0.03f : 0.25f);
	if(m_mode == ViewModelAddonEditorMode::Move)
		*target = ViewModelAddonConfig::QuantizePositionComponent(*target);
	else *target = NormalizeAngle(*target);
	MarkDirtyAndRefresh();
}

void ViewModelAddonEditor::PointerWheel(int delta, int x, int y) {
	if(m_catalogOpen) {
		if(m_catalogListRect.Contains(x, y) && !m_catalogMatches.empty()) {
			m_catalogHighlight = std::clamp(m_catalogHighlight - delta * 3,
				0, static_cast<int>(m_catalogMatches.size()) - 1);
		}
		return;
	}
	if(m_boneListRect.Contains(x, y) && !m_boneMatches.empty()) {
		m_boneScroll -= delta * 3;
		ClampBoneScroll();
		return;
	}
	if(x >= m_previewRect.left && x < m_previewRect.right
			&& y >= m_previewRect.top && y < m_previewRect.bottom) {
		m_previewTransform.cameraDistance = std::clamp(
			m_previewTransform.cameraDistance - delta * 3.0f, 8.0f, 1024.0f);
	}
}

void ViewModelAddonEditor::PointerReleased(int) { m_dragAction = 0; }

void ViewModelAddonEditor::DrawWindow() {
	if(!I::MatSystemSurface) return;
	if(!m_font) {
		m_font = I::MatSystemSurface->CreateFont();
		I::MatSystemSurface->SetFontGlyphSet(m_font, "Tahoma", FONT_TALL, 600,
			0, 0, FONTFLAG_OUTLINE, 0, 0);
	}
	int screenWidth = 0, screenHeight = 0;
	I::MatSystemSurface->GetScreenSize(screenWidth, screenHeight);
	if(screenWidth < 800 || screenHeight < 600) {
		Cancel("screen resolution is below 800x600");
		return;
	}
	const int windowWidth = (std::min)(screenWidth - 40, 1500);
	const int windowHeight = (std::min)(screenHeight - 40, 900);
	const int windowLeft = (screenWidth - windowWidth) / 2;
	const int windowTop = (screenHeight - windowHeight) / 2;
	const Rect window{windowLeft, windowTop, windowLeft + windowWidth, windowTop + windowHeight};
	const int headerBottom = window.top + 38;
	const int footerTop = window.bottom - 48;
	const int leftRight = window.left + 245;
	const int rightLeft = window.right - 345;
	m_previewRect = {leftRight + 8, headerBottom + 8, rightLeft - 8, footerTop - 8};
	m_hits.clear();

	DrawRect(window, Color{20, 22, 26, 248});
	DrawOutline(window, Color{120, 150, 180, 255});
	DrawText(m_font, "Necola ViewModel 挂件编辑器", window.left + 12, window.top + 9,
		Color{235, 240, 245, 255});
	DrawText(m_font, m_dirty ? "草稿未保存" : "草稿未修改", window.right - 135,
		window.top + 9, m_dirty ? Color{255, 190, 80, 255} : Color{150, 200, 155, 255});

	const Rect leftPanel{window.left + 1, headerBottom, leftRight, footerTop};
	const Rect rightPanel{rightLeft, headerBottom, window.right - 1, footerTop};
	DrawRect(leftPanel, Color{29, 32, 38, 255});
	DrawRect(rightPanel, Color{29, 32, 38, 255});
	DrawRect({m_previewRect.left, m_previewRect.top, m_previewRect.right, m_previewRect.bottom},
		Color{184, 188, 192, 255});
	if(!m_previewViewFitted) {
		m_previewViewFitted = m_preview.FitView(m_previewTransform,
			m_previewRect, ViewModelAddonPreviewView::PositiveY);
	}
	m_preview.Draw(m_previewRect, m_previewTransform);
	DrawOutline({m_previewRect.left, m_previewRect.top, m_previewRect.right, m_previewRect.bottom},
		Color{80, 95, 110, 255});
	ViewModelAddonPreviewAxisDirection axisDirections[3]{};
	if(m_preview.GetAxisDirections(axisDirections)) {
		const Color axisColors[3] = {
			Color{235, 80, 80, 255}, Color{90, 210, 105, 255}, Color{90, 145, 245, 255}
		};
		const char* axisNames[3] = {"X", "Y", "Z"};
		const int originX = m_previewRect.left + 42;
		const int originY = m_previewRect.bottom - 67;
		DrawRect({m_previewRect.left + 8, m_previewRect.bottom - 104,
			m_previewRect.left + 92, m_previewRect.bottom - 31},
			Color{35, 38, 43, 155});
		DrawOutline({m_previewRect.left + 8, m_previewRect.bottom - 104,
			m_previewRect.left + 92, m_previewRect.bottom - 31},
			Color{95, 100, 108, 190});
		for(int axis = 0; axis < 3; ++axis) {
			const float length = std::sqrt(axisDirections[axis].x * axisDirections[axis].x
				+ axisDirections[axis].y * axisDirections[axis].y);
			if(length <= 0.01f) {
				const int labelX = originX + (axis == 0 ? -20 : 7);
				const int labelY = originY + (axis == 2 ? 3 : -20);
				DrawRect({originX - 2, originY - 2, originX + 3, originY + 3},
					axisColors[axis]);
				DrawText(m_font, axisNames[axis], labelX, labelY, axisColors[axis]);
				continue;
			}
			const int endX = originX + static_cast<int>(std::lround(
				axisDirections[axis].x * 27.0f));
			const int endY = originY + static_cast<int>(std::lround(
				axisDirections[axis].y * 27.0f));
			DrawLine(originX, originY, endX, endY, axisColors[axis]);
			DrawText(m_font, axisNames[axis], endX + (endX >= originX ? 3 : -12),
				endY - 10, axisColors[axis]);
		}
	}
	if(m_mode == ViewModelAddonEditorMode::View) {
		const Rect help{m_previewRect.left + 1, m_previewRect.bottom - 29,
			m_previewRect.right - 1, m_previewRect.bottom - 1};
		DrawRect(help, Color{28, 31, 36, 220});
		DrawText(m_font, "左键拖动：旋转视角　右键拖动：平移画面　滚轮：缩放视图",
			help.left + 10, help.top + 4, Color{235, 238, 242, 255});
	}

	DrawText(m_font, "对象", leftPanel.left + 10, leftPanel.top + 8,
		Color{210, 220, 230, 255});
	int rowTop = leftPanel.top + 36;
	for(int object = 0; object <= static_cast<int>(m_draft.slots.size()); ++object) {
		const Rect row{leftPanel.left + 8, rowTop, leftPanel.right - 8, rowTop + ROW_HEIGHT};
		DrawRect(row, object == m_selectedObject
			? Color{55, 90, 120, 255} : Color{38, 42, 49, 255});
		std::string label = object == 0 ? "武器 ViewModel" : "";
		if(object > 0) {
			const auto& resolved = m_resolvedSlots[static_cast<std::size_t>(object - 1)];
			label = std::to_string(object) + ". " + resolved.displayName;
			if(!resolved.config.enabled) label += " [关]";
			else if(!resolved.valid) label += " [!]";
		}
		DrawText(m_font, label, row.left + 6, row.top + 3, Color{230, 230, 230, 255});
		AddHit(row, Action::SelectObject, object);
		rowTop += ROW_HEIGHT + 3;
	}
	const Rect addButton{leftPanel.left + 8, rowTop + 4, leftPanel.right - 8, rowTop + 32};
	DrawRect(addButton, Color{45, 75, 55, 255});
	DrawOutline(addButton, Color{90, 145, 100, 255});
	DrawText(m_font, "+ 添加挂件", addButton.left + 8, addButton.top + 4,
		Color{225, 245, 225, 255});
	AddHit(addButton, Action::OpenCatalog);

	DrawText(m_font, "快捷视图", leftPanel.left + 10, leftPanel.bottom - 135,
		Color{190, 200, 210, 255});
	const char* viewNames[6] = {"X正", "X负", "Y正", "Y负", "Z正", "Z负"};
	const int viewButtonWidth = 68;
	const int viewStartX = leftPanel.left + 8;
	const int viewStartY = leftPanel.bottom - 109;
	for(int view = 0; view < 6; ++view) {
		const int column = view % 3;
		const int row = view / 3;
		const Rect button{viewStartX + column * (viewButtonWidth + 5),
			viewStartY + row * 31,
			viewStartX + column * (viewButtonWidth + 5) + viewButtonWidth,
			viewStartY + row * 31 + 27};
		DrawRect(button, Color{43, 50, 60, 255});
		DrawOutline(button, Color{80, 100, 120, 255});
		DrawText(m_font, viewNames[view], button.left + 15, button.top + 3,
			Color{225, 232, 240, 255});
		AddHit(button, Action::SetViewPreset, view);
	}
	const Rect viewModelButton{viewStartX, viewStartY + 62,
		leftPanel.right - 8, viewStartY + 89};
	DrawRect(viewModelButton, Color{43, 50, 60, 255});
	DrawOutline(viewModelButton, Color{80, 100, 120, 255});
	DrawText(m_font, "V模视角", viewModelButton.left + 76,
		viewModelButton.top + 3, Color{225, 232, 240, 255});
	AddHit(viewModelButton, Action::SetViewPreset,
		static_cast<int>(ViewModelAddonPreviewView::ViewModel));

	int x = m_previewRect.left + 8;
	int y = m_previewRect.top + 8;
	const char* modeNames[] = {"视图", "移动", "旋转"};
	for(int mode = 0; mode < 3; ++mode) {
		const Rect button{x, y, x + 62, y + 26};
		DrawRect(button, static_cast<int>(m_mode) == mode
			? Color{60, 105, 145, 245} : Color{35, 40, 47, 235});
		DrawText(m_font, modeNames[mode], button.left + 10, button.top + 3,
			Color{235, 240, 245, 255});
		AddHit(button, Action::SelectMode, mode);
		x += 66;
	}
	if(m_mode != ViewModelAddonEditorMode::View) {
		x += 8;
		const char* axisNames[] = {"X", "Y", "Z"};
		for(int axis = 0; axis < 3; ++axis) {
			const Rect button{x, y, x + 34, y + 26};
			DrawRect(button, static_cast<int>(m_axis) == axis
				? Color{125, 75, 55, 245} : Color{35, 40, 47, 235});
			DrawText(m_font, axisNames[axis], button.left + 11, button.top + 3,
				Color{235, 240, 245, 255});
			AddHit(button, Action::SelectAxis, axis);
			x += 38;
		}
	}

	DrawText(m_font, m_selectedObject == 0 ? "武器预览变换（不保存）" : "挂件属性",
		rightPanel.left + 10, rightPanel.top + 8, Color{210, 220, 230, 255});
	int propertyY = rightPanel.top + 38;
	auto drawField = [&](const char* label, Field field, float value) {
		DrawText(m_font, label, rightPanel.left + 10, propertyY + 3, Color{180, 190, 200, 255});
		const Rect fieldRect{rightPanel.left + 85, propertyY, rightPanel.right - 112,
			propertyY + ROW_HEIGHT};
		const Rect decrement{fieldRect.right + 4, propertyY, fieldRect.right + 50,
			propertyY + ROW_HEIGHT};
		const Rect increment{decrement.right + 4, propertyY, rightPanel.right - 10,
			propertyY + ROW_HEIGHT};
		DrawRect(fieldRect, m_focusedField == field ? Color{55, 65, 75, 255}
			: Color{38, 42, 49, 255});
		DrawOutline(fieldRect, Color{80, 90, 105, 255});
		DrawText(m_font, m_focusedField == field ? m_editBuffer
			: FormatFloat(value, FieldDecimalPlaces(field)),
			fieldRect.left + 6, fieldRect.top + 3, Color{235, 235, 235, 255});
		AddHit(fieldRect, Action::FocusField, 0, field);
		DrawRect(decrement, Color{48, 53, 61, 255});
		DrawRect(increment, Color{48, 53, 61, 255});
		DrawOutline(decrement, Color{80, 90, 105, 255});
		DrawOutline(increment, Color{80, 90, 105, 255});
		const char* decrementText = IsPositionField(field) ? "-1"
			: IsAngleField(field) ? "-10"
			: field == Field::CameraBackwardDistance ? "-0.1" : "-0.2";
		const char* incrementText = IsPositionField(field) ? "+1"
			: IsAngleField(field) ? "+10"
			: field == Field::CameraBackwardDistance ? "+0.1" : "+0.2";
		DrawText(m_font, decrementText, decrement.left + 8, decrement.top + 3,
			Color{230, 232, 235, 255});
		DrawText(m_font, incrementText, increment.left + 7, increment.top + 3,
			Color{230, 232, 235, 255});
		AddHit(decrement, Action::AdjustField, -1, field);
		AddHit(increment, Action::AdjustField, 1, field);
		propertyY += ROW_HEIGHT + 4;
	};
	const ViewModelAddonSlotConfig* selected = SelectedSlot();
	m_boneListRect = {};
	m_boneScrollbarThumb = {};
	m_boneVisibleRows = 0;
	const Vector& position = selected ? selected->localPosition : m_previewTransform.assemblyPosition;
	const Vector& angles = selected ? selected->localAngles : m_previewTransform.assemblyAngles;
	drawField("位置 X", Field::PositionX, position.x);
	drawField("位置 Y", Field::PositionY, position.y);
	drawField("位置 Z", Field::PositionZ, position.z);
	drawField("角度 X", Field::AngleX, angles.x);
	drawField("角度 Y", Field::AngleY, angles.y);
	drawField("角度 Z", Field::AngleZ, angles.z);
	if(selected && SelectedSlotSupportsScale())
		drawField("缩放", Field::Scale, selected->scale);
	if(selected && SelectedSlotIsScope()) {
		drawField("镜头后移距离", Field::CameraBackwardDistance,
			selected->cameraBackwardDistance);
	}

	if(selected) {
		propertyY += 5;
		DrawText(m_font, "父骨骼", rightPanel.left + 10, propertyY + 3,
			Color{180, 190, 200, 255});
		const Rect search{rightPanel.left + 85, propertyY, rightPanel.right - 10,
			propertyY + ROW_HEIGHT};
		DrawRect(search, m_focusedField == Field::BoneQuery ? Color{55, 65, 75, 255}
			: Color{38, 42, 49, 255});
		DrawOutline(search, Color{80, 90, 105, 255});
		const std::string searchText = m_focusedField == Field::BoneQuery
			? m_editBuffer : m_boneQuery;
		DrawText(m_font, searchText.empty() ? "输入骨骼名筛选" : searchText,
			search.left + 6, search.top + 3, searchText.empty()
				? Color{125, 130, 140, 255} : Color{235, 235, 235, 255});
		AddHit(search, Action::FocusField, 0, Field::BoneQuery);
		propertyY += ROW_HEIGHT + 3;
		const std::string parentDisplay = !selected->parentBone.empty()
			? selected->parentBone
			: selected->parentIndex >= 0
				? "骨骼索引 " + std::to_string(selected->parentIndex)
				: "未选择";
		DrawText(m_font, "当前：" + parentDisplay + " | 匹配 "
			+ std::to_string(m_boneMatches.size()), rightPanel.left + 10,
			propertyY, Color{205, 210, 220, 255});
		propertyY += ROW_HEIGHT;
		const int actionY = rightPanel.bottom - 34;
		const int availableBoneRows = (std::max)(1, (actionY - propertyY - 4) / 22);
		const int visibleLimit = (std::min)(MAX_VISIBLE_BONES, availableBoneRows);
		const int visible = (std::min)(visibleLimit,
			static_cast<int>(m_boneMatches.size()));
		m_boneVisibleRows = visibleLimit;
		ClampBoneScroll();
		const int boneStart = m_boneScroll;
		m_boneListRect = {rightPanel.left + 10, propertyY,
			rightPanel.right - 10, propertyY + visibleLimit * 22};
		for(int row = 0; row < visible; ++row) {
			const int matchIndex = boneStart + row;
			const auto& match = m_boneMatches[static_cast<std::size_t>(matchIndex)];
			const Rect boneRow{rightPanel.left + 10, propertyY,
				rightPanel.right - 24, propertyY + 21};
			DrawRect(boneRow, matchIndex == m_boneHighlight
				? Color{52, 70, 88, 255} : Color{34, 37, 43, 255});
			DrawText(m_font, m_bones[static_cast<std::size_t>(match.index)].displayName,
				boneRow.left + 5, boneRow.top + 1, Color{215, 220, 225, 255});
			AddHit(boneRow, Action::SelectBone, match.index);
			propertyY += 22;
		}
		if(static_cast<int>(m_boneMatches.size()) > visibleLimit) {
			const Rect track{rightPanel.right - 20, m_boneListRect.top,
				rightPanel.right - 10, m_boneListRect.bottom};
			DrawRect(track, Color{27, 30, 35, 255});
			DrawOutline(track, Color{70, 78, 90, 255});
			const int trackHeight = track.bottom - track.top;
			const int thumbHeight = (std::max)(18, static_cast<int>(std::lround(
				static_cast<float>(trackHeight * visibleLimit) / m_boneMatches.size())));
			const int maximum = static_cast<int>(m_boneMatches.size()) - visibleLimit;
			const int thumbTop = track.top + static_cast<int>(std::lround(
				static_cast<float>((trackHeight - thumbHeight) * m_boneScroll) / maximum));
			m_boneScrollbarThumb = {track.left + 1, thumbTop,
				track.right - 1, thumbTop + thumbHeight};
			DrawRect(m_boneScrollbarThumb, Color{90, 105, 122, 255});
			AddHit(m_boneScrollbarThumb, Action::BeginBoneScroll);
		}

		const Rect enabled{rightPanel.left + 10, actionY, rightPanel.left + 108, actionY + 26};
		const Rect remove{enabled.right + 6, actionY, enabled.right + 94, actionY + 26};
		const Rect reset{remove.right + 6, actionY, rightPanel.right - 10, actionY + 26};
		DrawRect(enabled, selected->enabled ? Color{45, 85, 55, 255} : Color{85, 50, 50, 255});
		DrawRect(remove, Color{90, 48, 48, 255});
		DrawRect(reset, Color{55, 60, 70, 255});
		DrawText(m_font, selected->enabled ? "已启用" : "已禁用", enabled.left + 9,
			enabled.top + 3, Color{235, 235, 235, 255});
		DrawText(m_font, "删除", remove.left + 14, remove.top + 3, Color{245, 225, 225, 255});
		DrawText(m_font, "重置", reset.left + 10, reset.top + 3, Color{235, 235, 235, 255});
		AddHit(enabled, Action::ToggleEnabled);
		AddHit(remove, Action::DeleteSlot);
		AddHit(reset, Action::ResetTransform);
	} else {
		const Rect reset{rightPanel.left + 10, propertyY + 8, rightPanel.right - 10,
			propertyY + 36};
		DrawRect(reset, Color{55, 60, 70, 255});
		DrawText(m_font, "重置武器预览变换", reset.left + 10, reset.top + 4,
			Color{235, 235, 235, 255});
		AddHit(reset, Action::ResetTransform);
	}

	const Rect cancel{window.right - 270, footerTop + 10, window.right - 150, footerTop + 38};
	const Rect save{window.right - 140, footerTop + 10, window.right - 10, footerTop + 38};
	DrawRect(cancel, Color{70, 72, 78, 255});
	DrawRect(save, m_saveAvailable ? Color{45, 95, 62, 255} : Color{65, 65, 65, 255});
	DrawText(m_font, "取消", cancel.left + 40, cancel.top + 4, Color{240, 240, 240, 255});
	DrawText(m_font, "保存并关闭", save.left + 19, save.top + 4,
		m_saveAvailable ? Color{235, 250, 238, 255} : Color{150, 150, 150, 255});
	AddHit(cancel, Action::Cancel);
	if(m_saveAvailable) AddHit(save, Action::Save);
	DrawText(m_font, m_status, window.left + 12, footerTop + 15,
		m_saveAvailable ? Color{180, 195, 205, 255} : Color{245, 165, 90, 255});

	m_catalogListRect = {};
	if(m_catalogOpen) {
		const Rect picker{window.left + 70, window.top + 70, window.right - 70,
			window.bottom - 70};
		DrawRect(picker, Color{18, 20, 24, 252});
		DrawOutline(picker, Color{130, 155, 180, 255});
		DrawText(m_font, "选择挂件（Ready 的 type 1/type 2/type 3 可重复添加，type 4 限一个）",
			picker.left + 12, picker.top + 10, Color{235, 240, 245, 255});
		const Rect refresh{picker.right - 110, picker.top + 8, picker.right - 12, picker.top + 34};
		const Rect close{refresh.left - 86, picker.top + 8, refresh.left - 8, picker.top + 34};
		DrawRect(close, Color{65, 68, 75, 255});
		DrawText(m_font, "关闭", close.left + 21, close.top + 3,
			Color{235, 235, 240, 255});
		AddHit(close, Action::CloseCatalog);
		DrawRect(refresh, Color{45, 60, 75, 255});
		DrawText(m_font, "刷新目录", refresh.left + 12, refresh.top + 3,
			Color{230, 235, 240, 255});
		AddHit(refresh, Action::RefreshCatalog);
		const char* filterNames[5] = {"全部", "静态", "飘骨", "动态", "瞄准镜"};
		const int filterTop = picker.top + 43;
		for(int filter = 0; filter < 5; ++filter) {
			const Rect tab{picker.left + 12 + filter * 86, filterTop,
				picker.left + 92 + filter * 86, filterTop + 27};
			DrawRect(tab, static_cast<int>(m_catalogFilter) == filter
				? Color{55, 90, 120, 255} : Color{38, 42, 49, 255});
			DrawOutline(tab, Color{80, 100, 120, 255});
			DrawText(m_font, filterNames[filter], tab.left + 14, tab.top + 3,
				Color{230, 235, 240, 255});
			AddHit(tab, Action::SelectCatalogFilter, filter);
		}
		const auto& entries = F::ViewModelAddonCatalogMgr.Entries();
		const int count = static_cast<int>(m_catalogMatches.size());
		const int start = std::clamp(m_catalogHighlight - MAX_VISIBLE_CATALOG / 2,
			0, (std::max)(0, count - MAX_VISIBLE_CATALOG));
		int catalogY = picker.top + 78;
		m_catalogListRect = {picker.left + 12, catalogY,
			picker.right - 12, picker.bottom - 12};
		for(int row = 0; row < MAX_VISIBLE_CATALOG && start + row < count; ++row) {
			const int matchIndex = start + row;
			const int index = m_catalogMatches[static_cast<std::size_t>(matchIndex)];
			const auto& entry = entries[static_cast<std::size_t>(index)];
			const Rect item{picker.left + 12, catalogY, picker.right - 12,
				catalogY + ROW_HEIGHT};
			DrawRect(item, matchIndex == m_catalogHighlight ? Color{55, 82, 105, 255}
				: Color{32, 35, 41, 255});
			const std::string label = std::string("[")
				+ ViewModelAddonCatalog::TypeLabel(entry.type) + "]["
				+ ViewModelAddonCatalog::StatusLabel(entry.status) + "] " + entry.name;
			DrawText(m_font, label, item.left + 6, item.top + 3,
				IsReadyEditorEntry(entry) ? Color{225, 235, 225, 255}
					: Color{145, 145, 150, 255});
			AddHit(item, Action::SelectCatalog, index);
			catalogY += ROW_HEIGHT + 3;
		}
		if(m_catalogMatches.empty()) DrawText(m_font, "当前筛选中没有可显示的挂件",
			picker.left + 16, picker.top + 86, Color{200, 150, 120, 255});
	}
}
