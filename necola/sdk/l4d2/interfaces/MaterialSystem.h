#pragma once

#include "MatRenderContext.h"

class IMaterialVar;
class IMaterialSystemHardwareConfig;
struct MaterialSystem_Config_t;

typedef unsigned long FourCC;
typedef unsigned short MaterialVarSym_t;
typedef unsigned short MaterialHandle_t;

class IMaterial
{
public:
	virtual const char*				GetName() const = 0;
	virtual const char*				GetTextureGroupName() const = 0;
	virtual PreviewImageRetVal_t	GetPreviewImageProperties(int* width, int* height, ImageFormat* imageFormat, bool* isTranslucent) const = 0;
	virtual PreviewImageRetVal_t	GetPreviewImage(unsigned char* data, int width, int height, ImageFormat imageFormat) const = 0;
	virtual int						GetMappingWidth() = 0;
	virtual int						GetMappingHeight() = 0;
	virtual int						GetNumAnimationFrames() = 0;
	virtual bool					InMaterialPage(void) = 0;
	virtual	void					GetMaterialOffset(float* pOffset) = 0;
	virtual void					GetMaterialScale(float* pScale) = 0;
	virtual IMaterial*				GetMaterialPage(void) = 0;
	virtual IMaterialVar*			FindVar(const char* varName, bool* found, bool complain = true) = 0;
	virtual void					IncrementReferenceCount(void) = 0;
	virtual void					DecrementReferenceCount(void) = 0;
	virtual int 					GetEnumerationID(void) const = 0;
	virtual void					GetLowResColorSample(float s, float t, float* color) const = 0;
	virtual void					RecomputeStateSnapshots() = 0;
	virtual bool					IsTranslucent() = 0;
	virtual bool					IsAlphaTested() = 0;
	virtual bool					IsVertexLit() = 0;
	virtual void*					GetVertexFormat() const = 0;
	virtual bool					HasProxy(void) const = 0;
	virtual bool					UsesEnvCubemap(void) = 0;
	virtual bool					NeedsTangentSpace(void) = 0;
	virtual bool					NeedsPowerOfTwoFrameBufferTexture(bool bCheckSpecificToThisFrame = true) = 0;
	virtual bool					NeedsFullFrameBufferTexture(bool bCheckSpecificToThisFrame = true) = 0;
	virtual bool					NeedsSoftwareSkinning(void) = 0;
	virtual void					AlphaModulate(float alpha) = 0;
	virtual void					ColorModulate(float r, float g, float b) = 0;
	virtual void					SetMaterialVarFlag(MaterialVarFlags_t flag, bool on) = 0;
	virtual bool					GetMaterialVarFlag(MaterialVarFlags_t flag) const = 0;
	virtual void					GetReflectivity(Vector& reflect) = 0;
	virtual bool					GetPropertyFlag(MaterialPropertyTypes_t type) = 0;
	virtual bool					IsTwoSided() = 0;
	virtual void					SetShader(const char* pShaderName) = 0;
	virtual int						GetNumPasses(void) = 0;
	virtual int						GetTextureMemoryBytes(void) = 0;
	virtual void					Refresh() = 0;
	virtual bool					NeedsLightmapBlendAlpha(void) = 0;
	virtual bool					NeedsSoftwareLighting(void) = 0;
	virtual int						ShaderParamCount() const = 0;
	virtual IMaterialVar**			GetShaderParams(void) = 0;
	virtual bool					IsErrorMaterial() const = 0;
	virtual void					SetUseFixedFunctionBakedLighting(bool bEnable) = 0;
	virtual float					GetAlphaModulation() = 0;
	virtual void					GetColorModulation(float* r, float* g, float* b) = 0;

public:
	inline void						AddRef()  { IncrementReferenceCount(); }
	inline void						Release() { DecrementReferenceCount(); }
};

class IMaterialVar
{
public:
	virtual ITexture*			GetTextureValue(void) = 0;
	virtual char const*			GetName(void) const = 0;
	virtual MaterialVarSym_t	GetNameAsSymbol() const = 0;
	virtual void				SetFloatValue(float val) = 0;
	virtual void				SetIntValue(int val) = 0;
	virtual void				SetStringValue(char const* val) = 0;
	virtual char const*			GetStringValue(void) const = 0;
	virtual void				SetFourCCValue(FourCC type, void* pData) = 0;
	virtual void				GetFourCCValue(FourCC* type, void** ppData) = 0;
	virtual void				SetVecValue(float const* val, int numcomps) = 0;
	virtual void				SetVecValue(float x, float y) = 0;
	virtual void				SetVecValue(float x, float y, float z) = 0;
	virtual void				SetVecValue(float x, float y, float z, float w) = 0;
	virtual void				GetLinearVecValue(float* val, int numcomps) const = 0;
	virtual void				SetTextureValue(ITexture*) = 0;
	virtual IMaterial*			GetMaterialValue(void) = 0;
	virtual void				SetMaterialValue(IMaterial*) = 0;
	virtual bool				IsDefined() const = 0;
	virtual void				SetUndefined() = 0;
	virtual void				SetMatrixValue(VMatrix const& matrix) = 0;
	// Retail materialsystem.dll returns the matrix storage address from this
	// slot. The address can be null while the material variable is undefined,
	// so representing it as a C++ reference is not a valid ABI contract.
	virtual const VMatrix*		GetMatrixValue() = 0;
	virtual bool				MatrixIsIdentity() const = 0;
	virtual void				CopyFrom(IMaterialVar* pMaterialVar) = 0;
	virtual void				SetValueAutodetectType(char const* val) = 0;
	virtual IMaterial*			GetOwningMaterial() = 0;
	virtual void				SetVecComponentValue(float fVal, int nComponent) = 0;
	virtual int					GetIntValueInternal(void) const = 0;
	virtual float				GetFloatValueInternal(void) const = 0;
	virtual float const*		GetVecValueInternal() const = 0;
	virtual void				GetVecValueInternal(float* val, int numcomps) const = 0;
	virtual int					VectorSizeInternal() const = 0;
};

class ITexture
{
public:
	virtual const char*			GetName(void) const = 0;
	virtual int					GetMappingWidth() const = 0;
	virtual int					GetMappingHeight() const = 0;
	virtual int					GetActualWidth() const = 0;
	virtual int					GetActualHeight() const = 0;
	virtual int					GetNumActionFrames() const = 0;
	virtual bool				IsTranslucent() const = 0;
	virtual bool				IsMipmapped() const = 0;
	virtual void				GetLowResColorSample(float s, float t, float* color) const = 0;
	virtual void*				GetResourceData(unsigned int data_type, size_t* num_bytes) const = 0;
	virtual void				IncrementReferenceCount(void) = 0;
	virtual void				DecrementReferenceCount(void) = 0;
	virtual void				SetTextureRegenerator(void* texture_regen) = 0;
	virtual void				Download(void* rect = 0, int additional_creation_flags = 0) = 0;
	virtual int					GetApproximateVidMemBytes(void) const = 0;
	virtual bool				IsError() const = 0;
	virtual bool				IsVolumeTexture() const = 0;
	virtual int					GetMappingDepth() const = 0;
	virtual int					GetActualDepth() const = 0;
	virtual ImageFormat			GetImageFormat() const = 0;
	virtual NormalDecodeMode_t	GetNormalDecodeMode() const = 0;
	virtual bool				IsRenderTarget() const = 0;
	virtual bool				IsCubeMap() const = 0;
	virtual bool				IsNormalMap() const = 0;
	virtual bool				IsProcedural() const = 0;
	virtual void				DeleteIfUnreferenced() = 0;
	virtual void				SwapContents(ITexture* pOther) = 0;
	virtual unsigned int		GetFlags(void) const = 0;
	virtual void				ForceLODOverride(int iNumLodsOverrideUpOrDown) = 0;

public:
	inline void					AddRef()  { IncrementReferenceCount(); }
	inline void					Release() { DecrementReferenceCount(); }
};

// VMaterialSystem080 as implemented by L4D2's materialsystem.dll.  Only slots
// whose semantics and calling convention were verified from the game binary
// are named.  Reserved slots intentionally carry no callable contract.
class IMaterialSystem
{
public:
	virtual void ReservedSlot00() = 0;
	virtual void ReservedSlot01() = 0;
	virtual void ReservedSlot02() = 0;
	virtual void ReservedSlot03() = 0;
	virtual void ReservedSlot04() = 0;
	virtual void ReservedSlot05() = 0;
	virtual void ReservedSlot06() = 0;
	virtual void ReservedSlot07() = 0;
	virtual void ReservedSlot08() = 0;
	virtual void ReservedSlot09() = 0;
	virtual void ReservedSlot10() = 0;
	virtual void ReservedSlot11() = 0;
	virtual void ReservedSlot12() = 0;
	virtual void ReservedSlot13() = 0;
	virtual void ReservedSlot14() = 0;
	virtual void ReservedSlot15() = 0;
	virtual void ReservedSlot16() = 0;
	virtual void ReservedSlot17() = 0;
	virtual void ReservedSlot18() = 0;
	virtual void ReservedSlot19() = 0;
	virtual void ReservedSlot20() = 0;
	virtual void ReservedSlot21() = 0;
	virtual void ReservedSlot22() = 0;
	virtual void ReservedSlot23() = 0;
	virtual void ReservedSlot24() = 0;
	virtual void ReservedSlot25() = 0;
	virtual void ReservedSlot26() = 0;
	virtual void ReservedSlot27() = 0;
	virtual void ReservedSlot28() = 0;
	virtual void ReservedSlot29() = 0;
	virtual void							GetBackBufferDimensions(int& width, int& height) const = 0;
	virtual ImageFormat						GetBackBufferFormat() const = 0;
	virtual void ReservedSlot32() = 0;
	virtual void ReservedSlot33() = 0;
	virtual void ReservedSlot34() = 0;
	virtual void ReservedSlot35() = 0;
	virtual void ReservedSlot36() = 0;
	virtual void ReservedSlot37() = 0;
	virtual void ReservedSlot38() = 0;
	virtual void ReservedSlot39() = 0;
	virtual void ReservedSlot40() = 0;
	virtual void ReservedSlot41() = 0;
	virtual void ReservedSlot42() = 0;
	virtual void ReservedSlot43() = 0;
	virtual void ReservedSlot44() = 0;
	virtual void ReservedSlot45() = 0;
	virtual void ReservedSlot46() = 0;
	virtual void ReservedSlot47() = 0;
	virtual void ReservedSlot48() = 0;
	virtual void ReservedSlot49() = 0;
	virtual void ReservedSlot50() = 0;
	virtual void ReservedSlot51() = 0;
	virtual void ReservedSlot52() = 0;
	virtual void ReservedSlot53() = 0;
	virtual void ReservedSlot54() = 0;
	virtual void ReservedSlot55() = 0;
	virtual void ReservedSlot56() = 0;
	virtual void ReservedSlot57() = 0;
	virtual void ReservedSlot58() = 0;
	virtual void ReservedSlot59() = 0;
	virtual void ReservedSlot60() = 0;
	virtual void ReservedSlot61() = 0;
	virtual void ReservedSlot62() = 0;
	virtual void ReservedSlot63() = 0;
	virtual void ReservedSlot64() = 0;
	virtual void ReservedSlot65() = 0;
	virtual void ReservedSlot66() = 0;
	virtual void ReservedSlot67() = 0;
	virtual void ReservedSlot68() = 0;
	virtual void ReservedSlot69() = 0;
	virtual void ReservedSlot70() = 0;
	virtual void ReservedSlot71() = 0;
	virtual void ReservedSlot72() = 0;
	virtual void ReservedSlot73() = 0;
	virtual void ReservedSlot74() = 0;
	virtual void ReservedSlot75() = 0;
	virtual void ReservedSlot76() = 0;
	virtual ITexture*						FindTexture(char const* pTextureName, const char* pTextureGroupName, bool complain = true, int additional_creation_flags = 0) = 0;
	virtual bool							IsTextureLoaded(char const* pTextureName) const = 0;
	virtual ITexture*						CreateProceduralTexture(const char* pTextureName, const char* pTextureGroupName, int w, int h, ImageFormat fmt, int nFlags) = 0;
	virtual void							BeginRenderTargetAllocation() = 0;
	virtual void							EndRenderTargetAllocation() = 0;
	virtual ITexture*						CreateRenderTargetTexture(int w, int h, RenderTargetSizeMode_t sizeMode, ImageFormat format, MaterialRenderTargetDepth_t depth = MATERIAL_RT_DEPTH_SHARED) = 0;
	virtual ITexture*						CreateNamedRenderTargetTextureEx(const char* pRTName, int w, int h, RenderTargetSizeMode_t sizeMode, ImageFormat format, MaterialRenderTargetDepth_t depth = MATERIAL_RT_DEPTH_SHARED, unsigned int textureFlags = TEXTUREFLAGS_CLAMPS | TEXTUREFLAGS_CLAMPT, unsigned int renderTargetFlags = 0) = 0;
	virtual ITexture*						CreateNamedRenderTargetTexture(const char* pRTName, int w, int h, RenderTargetSizeMode_t sizeMode, ImageFormat format, MaterialRenderTargetDepth_t depth = MATERIAL_RT_DEPTH_SHARED, bool bClampTexCoords = true, bool bAutoMipMap = false) = 0;
	virtual ITexture*						CreateNamedRenderTargetTextureEx2(const char* pRTName, int w, int h, RenderTargetSizeMode_t sizeMode, ImageFormat format, MaterialRenderTargetDepth_t depth = MATERIAL_RT_DEPTH_SHARED, unsigned int textureFlags = TEXTUREFLAGS_CLAMPS | TEXTUREFLAGS_CLAMPT, unsigned int renderTargetFlags = 0) = 0;
	virtual void ReservedSlot86() = 0;
	virtual void ReservedSlot87() = 0;
	virtual void ReservedSlot88() = 0;
	virtual void ReservedSlot89() = 0;
	virtual void ReservedSlot90() = 0;
	virtual void ReservedSlot91() = 0;
	virtual void ReservedSlot92() = 0;
	virtual void ReservedSlot93() = 0;
	virtual void ReservedSlot94() = 0;
	virtual void ReservedSlot95() = 0;
	virtual IMatRenderContext*				GetRenderContext() = 0;
	virtual void ReservedSlot97() = 0;
	virtual void ReservedSlot98() = 0;
	virtual void ReservedSlot99() = 0;
	virtual void ReservedSlot100() = 0;
	virtual void ReservedSlot101() = 0;
	virtual void ReservedSlot102() = 0;
	virtual void ReservedSlot103() = 0;
	virtual void ReservedSlot104() = 0;
	virtual void ReservedSlot105() = 0;
	virtual void ReservedSlot106() = 0;
	virtual void ReservedSlot107() = 0;
	virtual void ReservedSlot108() = 0;
	virtual void ReservedSlot109() = 0;
	virtual void ReservedSlot110() = 0;
	virtual void ReservedSlot111() = 0;
	virtual void ReservedSlot112() = 0;
	virtual void ReservedSlot113() = 0;
	virtual void ReservedSlot114() = 0;
	virtual void							FinishRenderTargetAllocation(void) = 0;
	virtual void							ReEnableRenderTargetAllocation_IRealizeIfICallThisAllTexturesWillBeUnloadedAndLoadTimeWillSufferHorribly(void) = 0;
};

namespace I { inline IMaterialSystem* MaterialSystem = nullptr; }

inline bool IsErrorMaterial(IMaterial* pMat) {
	return !pMat || pMat->IsErrorMaterial();
}

inline bool IsErrorTexture(ITexture* pTex) {
	return !pTex || pTex->IsError();
}
