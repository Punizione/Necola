#include "ViewModelAddonPreviewRenderer.h"

#include "ViewModelAddonFixedPose.h"
#include "ViewModelAttachmentBridge.h"
#include "../../Vars.h"
#include "../../../sdk/l4d2/entities/IClientRenderable.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <utility>

namespace {

constexpr unsigned short INVALID_MODEL_INSTANCE = 0xffff;

void SetIdentity(matrix3x4_t& matrix) {
	std::memset(matrix, 0, sizeof(matrix));
	matrix[0][0] = matrix[1][1] = matrix[2][2] = 1.0f;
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

void InvertRigidTransform(const matrix3x4_t& input, matrix3x4_t& output) {
	for(int row = 0; row < 3; ++row) {
		for(int column = 0; column < 3; ++column)
			output[row][column] = input[column][row];
		output[row][3] = -(output[row][0] * input[0][3]
			+ output[row][1] * input[1][3]
			+ output[row][2] * input[2][3]);
	}
}

void AngleMatrix(const Vector& angles, const Vector& position, matrix3x4_t& matrix) {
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

void ScaleBasis(matrix3x4_t& matrix, float scale) {
	for(int row = 0; row < 3; ++row) {
		for(int column = 0; column < 3; ++column) matrix[row][column] *= scale;
	}
}

void BuildPreviewAttachmentRoot(const matrix3x4_t& parentBone,
		const matrix3x4_t& assemblyRoot, const Vector& localAngles,
		const Vector& localPosition, matrix3x4_t& output) {
	matrix3x4_t local{};
	matrix3x4_t rootInWeapon{};
	AngleMatrix(localAngles, localPosition, local);
	// Match runtime parenting exactly: the saved transform remains local to the
	// selected bone, while the rendered result inherits that bone's full pose.
	ConcatTransforms(parentBone, local, rootInWeapon);
	// The editor-only assembly transform remains outside the saved attachment
	// transform and moves the complete preview as one unit.
	ConcatTransforms(assemblyRoot, rootInWeapon, output);
}

struct PreviewViewDefinition {
	Vector angles{};
	int horizontalAxis = 0;
	int verticalAxis = 2;
	int depthAxis = 1;
	const char* name = "Y+";
};

PreviewViewDefinition ViewDefinition(ViewModelAddonPreviewView view) {
	switch(view) {
		case ViewModelAddonPreviewView::PositiveX:
			return {{0.0f, 180.0f, 0.0f}, 1, 2, 0, "X+"};
		case ViewModelAddonPreviewView::NegativeX:
			return {{0.0f, 0.0f, 0.0f}, 1, 2, 0, "X-"};
		case ViewModelAddonPreviewView::NegativeY:
			return {{0.0f, 90.0f, 0.0f}, 0, 2, 1, "Y-"};
		case ViewModelAddonPreviewView::PositiveZ:
			return {{90.0f, 0.0f, 0.0f}, 0, 1, 2, "Z+"};
		case ViewModelAddonPreviewView::NegativeZ:
			return {{-90.0f, 0.0f, 0.0f}, 0, 1, 2, "Z-"};
		case ViewModelAddonPreviewView::PositiveY:
		default:
			return {{0.0f, -90.0f, 0.0f}, 0, 2, 1, "Y+"};
	}
}

bool IsFiniteVector(const Vector& value) {
	return std::isfinite(value.x) && std::isfinite(value.y)
		&& std::isfinite(value.z);
}

Vector TransformPosition(const Vector& position, const matrix3x4_t& transform) {
	return Vector{
		transform[0][0] * position.x + transform[0][1] * position.y
			+ transform[0][2] * position.z + transform[0][3],
		transform[1][0] * position.x + transform[1][1] * position.y
			+ transform[1][2] * position.z + transform[1][3],
		transform[2][0] * position.x + transform[2][1] * position.y
			+ transform[2][2] * position.z + transform[2][3]
	};
}

bool CaptureVisibleMeshBounds(ViewModelAddonFixedPose& pose) {
	const studiohdr_t* header = pose.model && I::ModelInfo
		? I::ModelInfo->GetStudiomodel(pose.model) : nullptr;
	if(!header || header->numbodyparts <= 0 || pose.body < 0
			|| pose.bones.empty()) return false;

	const float infinity = std::numeric_limits<float>::infinity();
	Vector mins{infinity, infinity, infinity};
	Vector maxs{-infinity, -infinity, -infinity};
	bool capturedVertex = false;
	for(int bodyPartIndex = 0; bodyPartIndex < header->numbodyparts; ++bodyPartIndex) {
		const mstudiobodyparts_t* bodyPart = const_cast<studiohdr_t*>(header)
			->pBodypart(bodyPartIndex);
		if(!bodyPart || bodyPart->nummodels <= 0 || bodyPart->base <= 0) return false;
		const int selectedModel = (pose.body / bodyPart->base) % bodyPart->nummodels;
		const mstudiomodel_t* model = bodyPart->pModel(selectedModel);
		if(!model || model->numvertices < 0) return false;
		if(model->numvertices == 0) continue;
		const mstudiovertex_t* vertices = model->vertexdata.Vertex(0);
		if(!vertices) return false;

		for(int vertexIndex = 0; vertexIndex < model->numvertices; ++vertexIndex) {
			const mstudiovertex_t& vertex = vertices[vertexIndex];
			const int boneCount = static_cast<int>(vertex.m_BoneWeights.numbones);
			if(boneCount <= 0 || boneCount > 3 || !IsFiniteVector(vertex.m_vecPosition))
				continue;
			Vector skinned{};
			float totalWeight = 0.0f;
			bool validVertex = true;
			for(int weightIndex = 0; weightIndex < boneCount; ++weightIndex) {
				const float weight = vertex.m_BoneWeights.weight[weightIndex];
				const int bone = static_cast<unsigned char>(
					vertex.m_BoneWeights.bone[weightIndex]);
				if(!std::isfinite(weight) || weight < 0.0f
						|| bone >= static_cast<int>(pose.bones.size())) {
					validVertex = false;
					break;
				}
				const Vector transformed = TransformPosition(vertex.m_vecPosition,
					pose.bones[static_cast<std::size_t>(bone)].value);
				if(!IsFiniteVector(transformed)) {
					validVertex = false;
					break;
				}
				skinned.x += transformed.x * weight;
				skinned.y += transformed.y * weight;
				skinned.z += transformed.z * weight;
				totalWeight += weight;
			}
			if(!validVertex || !std::isfinite(totalWeight) || totalWeight <= 0.0001f)
				continue;
			skinned.x /= totalWeight;
			skinned.y /= totalWeight;
			skinned.z /= totalWeight;
			mins.x = std::min(mins.x, skinned.x);
			mins.y = std::min(mins.y, skinned.y);
			mins.z = std::min(mins.z, skinned.z);
			maxs.x = std::max(maxs.x, skinned.x);
			maxs.y = std::max(maxs.y, skinned.y);
			maxs.z = std::max(maxs.z, skinned.z);
			capturedVertex = true;
		}
	}
	if(!capturedVertex || !IsFiniteVector(mins) || !IsFiniteVector(maxs)) return false;
	pose.mins = mins;
	pose.maxs = maxs;
	pose.usesVisibleMeshBounds = true;
	return true;
}

class FixedPoseRenderable final : public IClientUnknown, public IClientRenderable {
public:
	~FixedPoseRenderable() override = default;

	void Prepare(const ViewModelAddonFixedPose& pose, const matrix3x4_t& root,
			std::vector<ViewModelAddonFixedPose::BoneMatrix> bones) {
		m_model = pose.model;
		m_skin = pose.skin;
		m_body = pose.body;
		m_mins = pose.mins;
		m_maxs = pose.maxs;
		m_origin = {root[0][3], root[1][3], root[2][3]};
		std::memcpy(m_root, root, sizeof(m_root));
		m_bones = std::move(bones);
	}

	void Reset() {
		m_model = nullptr;
		m_bones.clear();
		SetIdentity(m_root);
		m_origin = Vector{};
	}

	bool Ready() const { return m_model && !m_bones.empty(); }
	void SetRefEHandle(const CBaseHandle& handle) override { m_handle = handle; }
	const CBaseHandle& GetRefEHandle() const override { return m_handle; }
	ICollideable* GetCollideable() override { return nullptr; }
	IClientNetworkable* GetClientNetworkable() override { return nullptr; }
	IClientRenderable* GetClientRenderable() override { return this; }
	IClientEntity* GetIClientEntity() override { return nullptr; }
	C_BaseEntity* GetBaseEntity() override { return nullptr; }
	IClientThinkable* GetClientThinkable() override { return nullptr; }
	IClientModelRenderable* GetClientModelRenderable() override { return nullptr; }
	IClientAlphaProperty* GetClientAlphaProperty() override { return nullptr; }
	IClientUnknown* GetIClientUnknown() override { return this; }
	Vector const& GetRenderOrigin() override { return m_origin; }
	Vector const& GetRenderAngles() override { return m_angles; }
	bool ShouldDraw() override { return true; }
	bool IsTransparent() override { return false; }
	bool UsesPowerOfTwoFrameBufferTexture() override { return false; }
	bool UsesFullFrameBufferTexture() override { return false; }
	ClientRenderHandle_t& RenderHandle() override { return m_renderHandle; }
	const model_t* GetModel() const override { return m_model; }
	int DrawModel(int, const RenderableInstance_t&) override { return 0; }
	int GetBody() override { return m_body; }
	void GetColorModulation(float* color) override {
		color[0] = color[1] = color[2] = 1.0f;
	}
	bool LODTest() override { return true; }
	bool SetupBones(matrix3x4_t* output, int maxBones, int, float) override {
		if(!output || maxBones < static_cast<int>(m_bones.size())) return false;
		for(std::size_t index = 0; index < m_bones.size(); ++index)
			std::memcpy(output[index], m_bones[index].value, sizeof(matrix3x4_t));
		return true;
	}
	void SetupWeights(const matrix3x4_t*, int, float*, float*) override {}
	void DoAnimationEvents() override {}
	IPVSNotify* GetPVSNotifyInterface() override { return nullptr; }
	void GetRenderBounds(Vector& mins, Vector& maxs) override { mins = m_mins; maxs = m_maxs; }
	void GetRenderBoundsWorldspace(Vector& mins, Vector& maxs) override { mins = m_mins; maxs = m_maxs; }
	void GetShadowRenderBounds(Vector& mins, Vector& maxs, ShadowType_t) override { mins = m_mins; maxs = m_maxs; }
	bool ShouldReceiveProjectedTextures(int) override { return false; }
	bool GetShadowCastDistance(float*, ShadowType_t) const override { return false; }
	bool GetShadowCastDirection(Vector*, ShadowType_t) const override { return false; }
	bool IsShadowDirty() override { return false; }
	void MarkShadowDirty(bool) override {}
	IClientRenderable* GetShadowParent() override { return nullptr; }
	IClientRenderable* FirstShadowChild() override { return nullptr; }
	IClientRenderable* NextShadowPeer() override { return nullptr; }
	ShadowType_t ShadowCastType() override { return SHADOWS_NONE; }
	void CreateModelInstance() override {}
	int GetModelInstance() override { return INVALID_MODEL_INSTANCE; }
	void* __something() override { return nullptr; }
	const matrix3x4_t& RenderableToWorldTransform() override { return m_root; }
	int LookupAttachment(const char*) override { return 0; }
	bool GetAttachment(int, Vector&, Vector&) override { return false; }
	bool GetAttachment(int, matrix3x4_t&) override { return false; }
	float* GetRenderClipPlane() override { return nullptr; }
	int GetSkin() override { return m_skin; }
	void OnThreadedDrawSetup() override {}
	bool UsesFlexDelayedWeights() override { return false; }
	void RecordToolMessage() override {}
	bool ShouldDrawForSplitScreenUser(int) override { return true; }

private:
	const model_t* m_model = nullptr;
	int m_skin = 0;
	int m_body = 0;
	Vector m_origin{};
	Vector m_angles{};
	Vector m_mins{};
	Vector m_maxs{};
	ClientRenderHandle_t m_renderHandle = INVALID_CLIENT_RENDER_HANDLE;
	CBaseHandle m_handle;
	matrix3x4_t m_root{};
	std::vector<ViewModelAddonFixedPose::BoneMatrix> m_bones;
};

class PaintScope {
public:
	explicit PaintScope(const ViewModelAddonPreviewRect& rect) {
		if(I::MatSystemSurface) {
			I::MatSystemSurface->Begin3DPaint(rect.left, rect.top, rect.right, rect.bottom);
			m_active = true;
		}
	}
	~PaintScope() { if(m_active) I::MatSystemSurface->End3DPaint(); }
	bool Active() const { return m_active; }
private:
	bool m_active = false;
};

class RenderContextScope {
public:
	explicit RenderContextScope(IMatRenderContext* context) : m_context(context) {}
	~RenderContextScope() { if(m_context) m_context->Release(); }
	IMatRenderContext* Get() const { return m_context; }
private:
	IMatRenderContext* m_context = nullptr;
};

class MatrixScope {
public:
	explicit MatrixScope(IMatRenderContext* context) : m_context(context) {}
	void Push(int mode) {
		m_context->MatrixMode(mode);
		m_context->PushMatrix();
		m_modes.push_back(mode);
	}
	~MatrixScope() {
		for(auto found = m_modes.rbegin(); found != m_modes.rend(); ++found) {
			m_context->MatrixMode(*found);
			m_context->PopMatrix();
		}
		m_context->MatrixMode(MATERIAL_MODEL);
	}
private:
	IMatRenderContext* m_context;
	std::vector<int> m_modes;
};

class ViewportScope {
public:
	explicit ViewportScope(IMatRenderContext* context) : m_context(context) {
		m_context->GetViewport(m_x, m_y, m_width, m_height);
	}
	~ViewportScope() {
		m_context->Viewport(m_x, m_y, m_width, m_height);
	}
private:
	IMatRenderContext* m_context;
	int m_x = 0;
	int m_y = 0;
	int m_width = 0;
	int m_height = 0;
};

class CullModeScope {
public:
	explicit CullModeScope(IMatRenderContext* context) : m_context(context) {
		m_context->CullMode(MATERIAL_CULLMODE_CCW);
	}
	~CullModeScope() {
		m_context->CullMode(MATERIAL_CULLMODE_CW);
	}
private:
	IMatRenderContext* m_context;
};

class RenderViewStateScope {
public:
	RenderViewStateScope() {
		if(!I::RenderView) return;
		m_blend = I::RenderView->GetBlend();
		I::RenderView->GetColorModulation(m_color);
		const float white[3] = {1.0f, 1.0f, 1.0f};
		I::RenderView->SetBlend(1.0f);
		I::RenderView->SetColorModulation(white);
		m_active = true;
	}
	~RenderViewStateScope() {
		if(!m_active || !I::RenderView) return;
		I::RenderView->SetBlend(m_blend);
		I::RenderView->SetColorModulation(m_color);
	}
private:
	bool m_active = false;
	float m_blend = 1.0f;
	float m_color[3] = {1.0f, 1.0f, 1.0f};
};

} // namespace

struct ViewModelAddonPreviewRenderer::Impl {
	struct AddonPose {
		ViewModelAddonPreviewSlot slot;
		ViewModelAddonFixedPose pose;
		std::unique_ptr<FixedPoseRenderable> renderable;
	};

	ViewModelAddonFixedPose weapon;
	std::vector<AddonPose> addons;
	FixedPoseRenderable weaponRenderable;
	ViewModelAddonPreviewAxisDirection axisDirections[3]{};
	matrix3x4_t viewModelCalibration{};
	bool hasCameraBoneCalibration = false;
	bool axisDirectionsValid = false;
	bool open = false;
	bool drawResultReported = false;

	void BuildAddons(std::vector<ViewModelAddonPreviewSlot>& slots,
			std::string& error) {
		std::vector<AddonPose> rebuilt;
		rebuilt.reserve(slots.size());
		for(auto& slot : slots) {
			if(!slot.config.enabled || !slot.valid) continue;
			AddonPose addon;
			addon.slot = slot;
			addon.renderable = std::make_unique<FixedPoseRenderable>();
			auto reusable = std::find_if(addons.begin(), addons.end(), [&](const AddonPose& existing) {
				return existing.slot.mdl == slot.mdl && existing.slot.type == slot.type;
			});
			if(reusable != addons.end()) {
				addon.pose = reusable->pose;
			} else {
				const model_t* model = I::ModelInfo
					? I::ModelInfo->FindOrLoadModel(slot.mdl.c_str()) : nullptr;
				std::string poseError;
				// All runtime attachment types are initialized on
				// idle at cycle zero. Capture that same fixed basis for preview;
				// using the type 1 reference pose makes its saved angles disagree
				// whenever idle contains a root-bone rotation.
				const bool captured = ViewModelAddonFixedPoseResolver::Capture(model, 0, 0,
					addon.pose, poseError,
					// Preserve type 2's accepted fallback behavior. Type 1 and
					// type 3 and type 4 must match the runtime entity's idle basis exactly.
					slot.type == ViewModelAddonType::Jiggle);
				if(!captured) {
					slot.valid = false;
					slot.error = poseError.empty()
						? "could not build fixed addon preview" : std::move(poseError);
					if(error.empty()) error = slot.error;
					continue;
				}
			}
			addon.pose.scale = ViewModelAddonSupportsScale(slot.type)
				? slot.config.scale : 1.0f;
			rebuilt.push_back(std::move(addon));
		}
		addons = std::move(rebuilt);
	}

	int DrawPose(FixedPoseRenderable& renderable, const ViewModelAddonFixedPose& pose,
			const matrix3x4_t& root,
			std::vector<ViewModelAddonFixedPose::BoneMatrix> bones) {
		renderable.Prepare(pose, root, std::move(bones));
		if(!renderable.Ready()) return 0;
		const matrix3x4_t& stableRoot = renderable.RenderableToWorldTransform();
		return I::ModelRender->DrawModel(STUDIO_RENDER | STUDIO_NOSHADOWS,
			&renderable, INVALID_MODEL_INSTANCE, -1, pose.model,
			renderable.GetRenderOrigin(), renderable.GetRenderAngles(),
			pose.skin, pose.body, 0, &stableRoot, nullptr);
	}
};

ViewModelAddonPreviewRenderer::ViewModelAddonPreviewRenderer()
	: m_impl(std::make_unique<Impl>()) {}

ViewModelAddonPreviewRenderer::~ViewModelAddonPreviewRenderer() = default;

bool ViewModelAddonPreviewRenderer::Open(const model_t* weaponModel, int skin,
		int body, int weaponSequence,
		std::vector<ViewModelAddonPreviewSlot>& slots, std::string& error) {
	Close();
	error.clear();
	if(!I::MatSystemSurface || !I::MaterialSystem || !I::ModelRender
			|| !I::ModelInfo || !F::ViewModelAttachmentEntityBridge.Available()) {
		error = "preview renderer dependencies are unavailable";
		return false;
	}
	if(weaponSequence < 0 || !ViewModelAddonFixedPoseResolver::Capture(
			weaponModel, skin, body,
			m_impl->weapon, error, false, weaponSequence)) {
		Close();
		return false;
	}
	CaptureVisibleMeshBounds(m_impl->weapon);
	SetIdentity(m_impl->viewModelCalibration);
	m_impl->hasCameraBoneCalibration = false;
	if(const studiohdr_t* header = I::ModelInfo->GetStudiomodel(weaponModel)) {
		const int cameraBone = ViewModelAddonFixedPoseResolver::FindCameraBone(header);
		if(cameraBone >= 0
				&& cameraBone < static_cast<int>(m_impl->weapon.bones.size())) {
			InvertRigidTransform(
				m_impl->weapon.bones[static_cast<std::size_t>(cameraBone)].value,
				m_impl->viewModelCalibration);
			m_impl->hasCameraBoneCalibration = true;
		}
	}
	m_impl->BuildAddons(slots, error);
	m_impl->open = true;
	return true;
}

bool ViewModelAddonPreviewRenderer::RebuildSlots(
		std::vector<ViewModelAddonPreviewSlot>& slots, std::string& error) {
	if(!m_impl->open) {
		error = "preview renderer is closed";
		return false;
	}
	error.clear();
	m_impl->BuildAddons(slots, error);
	return true;
}

bool ViewModelAddonPreviewRenderer::FitView(
		ViewModelAddonPreviewTransform& transform,
		const ViewModelAddonPreviewRect& rect,
		ViewModelAddonPreviewView view) const {
	if(!m_impl || !m_impl->open || rect.right <= rect.left
			|| rect.bottom <= rect.top) return false;
	const Vector& mins = m_impl->weapon.mins;
	const Vector& maxs = m_impl->weapon.maxs;
	if(!std::isfinite(mins.x) || !std::isfinite(mins.y)
			|| !std::isfinite(mins.z) || !std::isfinite(maxs.x)
			|| !std::isfinite(maxs.y) || !std::isfinite(maxs.z)
			|| maxs.x < mins.x || maxs.y < mins.y || maxs.z < mins.z) {
		return false;
	}

	transform.cameraTarget = Vector{
		(mins.x + maxs.x) * 0.5f,
		(mins.y + maxs.y) * 0.5f,
		(mins.z + maxs.z) * 0.5f
	};
	if(view == ViewModelAddonPreviewView::ViewModel) {
		// ViewModel meshes and their fixed bone pose are already authored in the
		// camera-relative +X-forward coordinate system. Equal target/distance X
		// values cancel the inspection dolly and leave the camera at its origin.
		transform.cameraTarget = Vector{64.0f, 0.0f, 0.0f};
		transform.cameraAngles = Vector{};
		transform.cameraPan = Vector{};
		transform.cameraDistance = 64.0f;
		transform.viewModelView = true;
		if(G::Vars.viewModelAddonLog) {
			spdlog::info(
				"[ViewModelAddonEditor] preview fit view=ViewModel projection=editor-panel calibration={}",
				m_impl->hasCameraBoneCalibration ? "attach_camera" : "model-origin");
		}
		return true;
	}
	const PreviewViewDefinition definition = ViewDefinition(view);
	transform.cameraAngles = definition.angles;
	transform.cameraPan = Vector{};
	transform.viewModelView = false;
	const Vector halfExtents{
		std::max((maxs.x - mins.x) * 0.5f, 1.0f),
		std::max((maxs.y - mins.y) * 0.5f, 1.0f),
		std::max((maxs.z - mins.z) * 0.5f, 1.0f)
	};
	const float aspect = static_cast<float>(rect.right - rect.left)
		/ static_cast<float>(rect.bottom - rect.top);
	const float tanHalfHorizontal = std::tan(DEG2RADF(45.0f * 0.5f));
	const float tanHalfVertical = tanHalfHorizontal / std::max(aspect, 0.1f);
	const float planarDistance = std::max(
		halfExtents[definition.horizontalAxis] / tanHalfHorizontal,
		halfExtents[definition.verticalAxis] / tanHalfVertical);
	// Keep a stable border around the visible mesh and enough depth clearance
	// for the nearest corner. This same calculation drives the default view and
	// every shortcut, so changing direction cannot leave stale framing state.
	transform.cameraDistance = std::clamp(
		halfExtents[definition.depthAxis] + planarDistance * 1.15f + 2.0f,
		8.0f, 1024.0f);

	if(G::Vars.viewModelAddonLog) {
		spdlog::info(
			"[ViewModelAddonEditor] preview fit view={} source={} bounds=({:.2f},{:.2f},{:.2f})-({:.2f},{:.2f},{:.2f}) target=({:.2f},{:.2f},{:.2f}) distance={:.2f}",
			definition.name,
			m_impl->weapon.usesVisibleMeshBounds ? "visible-mesh" : "model",
			mins.x, mins.y, mins.z, maxs.x, maxs.y, maxs.z,
			transform.cameraTarget.x, transform.cameraTarget.y,
			transform.cameraTarget.z, transform.cameraDistance);
	}
	return true;
}

void ViewModelAddonPreviewRenderer::Draw(const ViewModelAddonPreviewRect& rect,
		const ViewModelAddonPreviewTransform& transform) {
	if(!m_impl->open || !I::MatSystemSurface || !I::MaterialSystem
			|| !I::ModelRender || rect.right <= rect.left || rect.bottom <= rect.top) return;

	PaintScope paint(rect);
	if(!paint.Active()) return;
	RenderContextScope contextScope(I::MaterialSystem->GetRenderContext());
	IMatRenderContext* context = contextScope.Get();
	if(!context) return;

	const int width = rect.right - rect.left;
	const int height = rect.bottom - rect.top;
	const float projectionFov = 45.0f;
	const float projectionAspect = static_cast<float>(width) / height;
	RenderViewStateScope renderViewState;
	CullModeScope cullMode(context);
	ViewportScope viewport(context);
	MatrixScope matrices(context);
	matrices.Push(MATERIAL_PROJECTION);
	context->LoadIdentity();
	context->PerspectiveX(projectionFov, projectionAspect, 1.0, 4096.0);
	matrices.Push(MATERIAL_VIEW);
	context->LoadIdentity();
	// Use the material system's native matrix operations. A hand-authored
	// VMatrix passed through LoadMatrix follows a different storage/convention
	// boundary in retail L4D2 and only the X+ preset happened to remain visible.
	// Pan is applied first so it stays in screen space while the camera orbits.
	context->Translate(transform.cameraPan.x, transform.cameraPan.y, 0.0f);
	context->Rotate(-90.0f, 1.0f, 0.0f, 0.0f);
	context->Rotate(90.0f, 0.0f, 0.0f, 1.0f);
	context->Translate(transform.cameraDistance, 0.0f, 0.0f);
	context->Rotate(-transform.cameraAngles.z, 1.0f, 0.0f, 0.0f);
	context->Rotate(-transform.cameraAngles.x, 0.0f, 1.0f, 0.0f);
	context->Rotate(-transform.cameraAngles.y, 0.0f, 0.0f, 1.0f);
	context->Translate(-transform.cameraTarget.x, -transform.cameraTarget.y,
		-transform.cameraTarget.z);
	VMatrix viewMatrix{};
	context->GetMatrix(MATERIAL_VIEW, &viewMatrix);
	matrices.Push(MATERIAL_MODEL);
	context->LoadIdentity();
	context->Viewport(0, 0, width, height);
	context->ClearColor4ub(184, 188, 192, 255);
	context->ClearBuffers(true, true, false);
	context->Viewport(0, 0, width, height);

	matrix3x4_t assemblyRoot{};
	AngleMatrix(transform.assemblyAngles, transform.assemblyPosition, assemblyRoot);
	if(transform.viewModelView && m_impl->hasCameraBoneCalibration) {
		matrix3x4_t calibrated{};
		ConcatTransforms(m_impl->viewModelCalibration, assemblyRoot, calibrated);
		std::memcpy(assemblyRoot, calibrated, sizeof(assemblyRoot));
	}
	m_impl->axisDirectionsValid = true;
	for(int axis = 0; axis < 3; ++axis) {
		const float screenX = viewMatrix[0][0] * assemblyRoot[0][axis]
			+ viewMatrix[0][1] * assemblyRoot[1][axis]
			+ viewMatrix[0][2] * assemblyRoot[2][axis];
		const float screenY = -(viewMatrix[1][0] * assemblyRoot[0][axis]
			+ viewMatrix[1][1] * assemblyRoot[1][axis]
			+ viewMatrix[1][2] * assemblyRoot[2][axis]);
		const float length = std::sqrt(screenX * screenX + screenY * screenY);
		if(!std::isfinite(length) || length <= 0.0001f) {
			m_impl->axisDirections[axis] = {};
			continue;
		}
		m_impl->axisDirections[axis] = {screenX / length, screenY / length};
	}
	std::vector<ViewModelAddonFixedPose::BoneMatrix> weaponBones(
		m_impl->weapon.bones.size());
	for(std::size_t index = 0; index < weaponBones.size(); ++index)
		ConcatTransforms(assemblyRoot, m_impl->weapon.bones[index].value,
			weaponBones[index].value);
	int submittedModels = 1;
	int nonZeroDrawResults = m_impl->DrawPose(m_impl->weaponRenderable,
		m_impl->weapon, assemblyRoot, std::move(weaponBones)) != 0 ? 1 : 0;

	for(const auto& addon : m_impl->addons) {
		const int parentBone = addon.slot.parentBone;
		if(parentBone < 0 || parentBone >= static_cast<int>(m_impl->weapon.bones.size()))
			continue;
		matrix3x4_t addonRoot{};
		BuildPreviewAttachmentRoot(
			m_impl->weapon.bones[static_cast<std::size_t>(parentBone)].value,
			assemblyRoot, addon.slot.config.localAngles,
			addon.slot.config.localPosition, addonRoot);
		ScaleBasis(addonRoot, addon.pose.scale);
		std::vector<ViewModelAddonFixedPose::BoneMatrix> addonBones(
			addon.pose.bones.size());
		for(std::size_t index = 0; index < addonBones.size(); ++index)
			ConcatTransforms(addonRoot, addon.pose.bones[index].value,
				addonBones[index].value);
		if(!addon.renderable) continue;
		++submittedModels;
		if(m_impl->DrawPose(*addon.renderable, addon.pose, addonRoot,
				std::move(addonBones)) != 0) {
			++nonZeroDrawResults;
		}
	}

	// IVModelRender may defer work with mat_queue_mode 2. All renderables and
	// bone arrays remain distinct and unchanged until the one panel-level flush
	// completes, then their transient pose data can be released safely.
	context->Flush();
	if(!m_impl->drawResultReported && G::Vars.viewModelAddonLog) {
		spdlog::info(
			"[ViewModelAddonEditor] preview submitted {} model(s), {} DrawModel call(s) returned non-zero",
			submittedModels, nonZeroDrawResults);
		m_impl->drawResultReported = true;
	}
	m_impl->weaponRenderable.Reset();
	for(auto& addon : m_impl->addons) {
		if(addon.renderable) addon.renderable->Reset();
	}
}

bool ViewModelAddonPreviewRenderer::GetAxisDirections(
		ViewModelAddonPreviewAxisDirection (&directions)[3]) const {
	if(!m_impl || !m_impl->axisDirectionsValid) return false;
	for(int axis = 0; axis < 3; ++axis) directions[axis] = m_impl->axisDirections[axis];
	return true;
}

void ViewModelAddonPreviewRenderer::Close() {
	if(!m_impl) return;
	m_impl->weaponRenderable.Reset();
	for(auto& addon : m_impl->addons) {
		if(addon.renderable) addon.renderable->Reset();
	}
	m_impl->addons.clear();
	m_impl->weapon = {};
	SetIdentity(m_impl->viewModelCalibration);
	m_impl->hasCameraBoneCalibration = false;
	m_impl->axisDirectionsValid = false;
	m_impl->open = false;
	m_impl->drawResultReported = false;
}

bool ViewModelAddonPreviewRenderer::IsOpen() const {
	return m_impl && m_impl->open;
}
