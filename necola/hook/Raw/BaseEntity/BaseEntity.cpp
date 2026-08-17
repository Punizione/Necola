#include "BaseEntity.h"
#include <spdlog/spdlog.h>
#include "../../Feature/AdsSupport/AdsSupport.h"
#include "../../Vars.h"

using namespace Hooks;



void __fastcall BaseEntity::SetParents::Detour(C_BaseEntity* pThis, void* edx, C_BaseEntity* pParentEntity, int iParentAttachment)
{
	
	if(pThis->IsBaseCombatWeapon()) {
		C_BaseCombatWeapon* pCombatWeapon = pThis->MyCombatWeaponPointer();
		if (pCombatWeapon) {
			spdlog::debug("[NecolaPolymorphis]BaseEntity::SetParents-> GetWorldModel:[{}]", pCombatWeapon->GetWorldModel());
		}
	}

	Func.Original<FN>()(pThis, edx, pParentEntity, iParentAttachment);
}

void __fastcall BaseEntity::MakeTracer::Detour(C_BaseEntity* pThis, void* edx, const Vector& vecTracerSrc, const trace_t& tr, int iTracerType)
{
    // ADS弹道起始点修正：
    // 问题根源：无ADS专属开火动画时，引擎使用普通开火序列，SetSequence使骨骼缓存失效。
    // UTIL_Tracer内部调用viewModel->GetAttachment(attach_muzzle)会以普通开火姿态重算骨骼，
    // 导致弹道粒子起点在非ADS枪口位置（跑偏）。
    // 修正：在调用原始MakeTracer前，对viewModel调用引擎的SetSequence(adsIdleSeq)，
    // 该函数同时写入ADS空闲序列并调用InvalidateBoneCache，
    // 使UTIL_Tracer内部的GetAttachment触发以ADS空闲序列重算骨骼，得到正确的ADS枪口坐标。
    // if (G::Vars.enableAdsSupport && pThis->IsBaseCombatWeapon() && F::AdsMgr.IsAdsActive()) {
    //     if (I::EngineClient && I::EngineClient->IsConnected() && I::EngineClient->IsInGame()) {
    //         auto* pLocalEnt = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer());
    //         C_TerrorPlayer* pLocal = pLocalEnt ? pLocalEnt->As<C_TerrorPlayer*>() : nullptr;
    //         if (pLocal && !pLocal->deadflag()) {
    //             C_TerrorWeapon* pWeapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
    //             if (pWeapon && pWeapon->entindex() == pThis->entindex()) {
    //                 auto* pVMEnt = pLocal->m_hViewModel();
    //                 C_BaseViewModel* viewModel = pVMEnt ? pVMEnt->As<C_BaseViewModel*>() : nullptr;
    //                 if (viewModel) {
    //                     int adsIdleSeq = F::AdsMgr.GetAdsIdleSeq();
    //                     if (adsIdleSeq != -1) {
    //                         // 调用引擎SetSequence：写入adsIdleSeq并触发骨骼缓存失效
    //                         // 后续UTIL_Tracer内部的GetAttachment将以ADS空闲序列重算骨骼
    //                         using SetSeqFN = void(__fastcall*)(C_BaseAnimating*, void*, int);
    //                         reinterpret_cast<SetSeqFN>(U::Offsets.m_dwSetSequence)(
    //                             viewModel->GetBaseAnimating(), nullptr, adsIdleSeq);
    //                     }
    //                 }
    //             }
    //         }
    //     }
    // }

    Func.Original<FN>()(pThis, edx, vecTracerSrc, tr, iTracerType);
}

void BaseEntity::Init()
{
	//SetParents
	{
		using namespace SetParents;

		const FN pfSetParents = reinterpret_cast<FN>(U::Offsets.m_dwSetParents);
		if( pfSetParents ) {
			Func.Init(pfSetParents, &Detour);
		}
		
	}

	//MakeTracer
	{
		using namespace MakeTracer;

		const FN pfMakeTracer = reinterpret_cast<FN>(U::Offsets.m_dwMakeTracer);
		if( pfMakeTracer ) {
			//Func.Init(pfMakeTracer, &Detour);
		}
	}

	// FireBullets and TraceAttack hooks removed - no longer needed
	// DamageShower now uses m_iHealth RecvProxy hook instead
}
