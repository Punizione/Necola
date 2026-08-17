#include "WeaponTracersInlineHook.h"
#include "EngineParticleManager.h"
#include "../../Vars.h"
#include <spdlog/spdlog.h>

namespace F {
	// 1.st 220 227
	// 0x100FA700 - 0x100FA4E0
	// 0x100FA707 - 0x100FA4E0
	// 2.nd 2C4	2C9
	// 0x100FA7A4 - 0x100FA4E0
	// 0x100FA7A9 - 0x100FA4E0
	const DWORD ParticleTracerCallbackHook::PARTICLE_TRACER_TARGET_OFFSET = 0x2C4;  
	const DWORD ParticleTracerCallbackHook::PARTICLE_TRACER_RETURN_OFFSET = 0x2C9;  


	const DWORD WeaponTracersChange::WEAPON_TRACERS_TARGET_OFFSET = 0x16C;  // 0x100162FC - 0x10016190
	const DWORD WeaponTracersChange::WEAPON_TRACERS_RETURN_OFFSET = 0x171;  // 0x10016301 - 0x10016190


	DWORD g_ParticleTracerTargetAddress = 0;

	DWORD g_WeaponTracersReturnAddress = 0;

	void ParticleTracerCallbackHook::SetBaseFunctionAddress(DWORD baseAddress) {

		m_BaseFunctionAddress = baseAddress;

		if (!m_ParticleTracerIsHooked) {
			m_ParticleTracerTargetAddress = m_BaseFunctionAddress + PARTICLE_TRACER_TARGET_OFFSET;
			m_ParticleTracerReturnAddress = m_BaseFunctionAddress + PARTICLE_TRACER_RETURN_OFFSET;
			g_ParticleTracerTargetAddress = m_ParticleTracerReturnAddress; // 更新全局变量
		}
	}


	void WeaponTracersChange::SetBaseFunctionAddress(DWORD baseAddress) {

		m_BaseFunctionAddress = baseAddress;

		if (!m_WeaponTracersIsHooked) {
			m_WeaponTracersTargetAddress = m_BaseFunctionAddress + WEAPON_TRACERS_TARGET_OFFSET;
			m_WeaponTracersReturnAddress = m_BaseFunctionAddress + WEAPON_TRACERS_RETURN_OFFSET;
			g_WeaponTracersReturnAddress = m_WeaponTracersReturnAddress; // 更新全局变量
		}
	}


	int ParticleTracerCallbackHook::CheckWeaponTracers(int effectIndex)
	{
		if(!G::Particle.containsTracerIndex(effectIndex)) {
			return effectIndex & 0xFF;
		}
		// spdlog::debug("[ParticleTracerCallbackHook]CheckWeaponTracers: effectIndex[{}] ", effectIndex);
		// if(effectIndex < 0 && G::Particle)
		return effectIndex;
	}


	const char* WeaponTracersChange::GetDynamicWeaponTracers(C_BaseEntity* pEntity) {
		
		const char* ret = "weapon_tracers";
		if(pEntity->IsBaseCombatCharacter()) {
			C_BaseCombatCharacter* pCharacter = pEntity->MyCombatCharacterPointer();
			if(pCharacter) {
				// Self-only mode: skip other players' tracers
				if (G::Vars.tracerOnlySelf && I::EngineClient
						&& pCharacter->entindex() != I::EngineClient->GetLocalPlayer()) {
					return ret;
				}
				C_TerrorWeapon* pWeapon = pCharacter->GetActiveWeapon()->As<C_TerrorWeapon*>();
				if(pWeapon) {
					int weaponClassId = pWeapon->GetClientClass()->m_ClassID;
					if(G::Util.isTracerChangerSupport(weaponClassId)) {
						
						if(!G::Particle.isEmptyCustomQcTracer(pWeapon->m_iViewModelIndex())) {
							if(G::Particle.hasTracersQc(pWeapon->m_iViewModelIndex())) {
								const char* tracerExclusiveName = G::Particle.getTracersQc(pWeapon->m_iViewModelIndex()).c_str();
								return tracerExclusiveName;
								// if(F::ParticleMgr.FindParticleSystem(tracerExclusiveName)) {
								// 	return tracerExclusiveName;
								// }
							} 
						}
						

						if(weaponClassId == CPistol) {
							if(pWeapon->IsDualWielding()) {
								if(G::Particle.hasTracersConfig(NECOLA_WEAPON_PISTOL_DUAL)) {
									const char* tracerConfigName = G::Particle.getTracersConfig(NECOLA_WEAPON_PISTOL_DUAL).c_str();
									return tracerConfigName;
									// if(F::ParticleMgr.FindParticleSystem(tracerConfigName)) {
									// 	return tracerConfigName;
									// }
								}
								if(G::Particle.hasTracersLoaded("weapon_tracers_pistol_dual")) {
									return "weapon_tracers_pistol_dual";
								}	
								// if(F::ParticleMgr.FindParticleSystem("weapon_tracers_pistol_dual")) {
								// 	return "weapon_tracers_pistol_dual";
								// }
							}
						}

						int weaponID = pWeapon->GetWeaponID();
						if(G::Particle.hasTracersConfig(weaponID)) {
							const char* tracerConfigName = G::Particle.getTracersConfig(weaponID).c_str();
							// spdlog::debug("[ParticleTracerCallbackHook]GetDynamicWeaponTracers: tracerConfigName[{}] ", tracerConfigName);
							return tracerConfigName;
							// if(F::ParticleMgr.FindParticleSystem(tracerConfigName)) {
							// 	return tracerConfigName;
							// }
						}
						const char* tracerName = G::Util.getWeaponTracerName(weaponClassId);
						if(G::Particle.hasTracersLoaded(tracerName)) {
							return tracerName;
						}
						// if(F::ParticleMgr.FindParticleSystem(tracerName)) {
						// 	return tracerName;
						// }
						

						const char* tracerTypeName = G::Util.getWeaponTracerTypeName(weaponClassId);
						if(G::Particle.hasTracersLoaded(tracerTypeName)) {
							return tracerTypeName;
						}
						// if(F::ParticleMgr.FindParticleSystem(tracerTypeName)) {
						// 	return tracerTypeName;
						// }

					}
				}
			}

		}
		return ret;
	}


	bool ParticleTracerCallbackHook::InstallHook() {
		bool success = true;
		if (!m_ParticleTracerIsHooked) {
			// spdlog::debug("[ParticleTracerCallbackHook]InstallHook: m_ParticleTracerTargetAddress[{}] m_ParticleTracerReturnAddress[{}]", m_ParticleTracerTargetAddress, m_ParticleTracerReturnAddress);
			
			memcpy(m_ParticleTracerOriginalInstructions, (LPVOID)m_ParticleTracerTargetAddress, 5);

			DWORD particleTracersHookAddress = (DWORD)ParticleTracerCallbackHandler;
			DWORD jmpOffset = particleTracersHookAddress - m_ParticleTracerTargetAddress - 5;

			m_ParticleTracerPatchInstructions[0] = 0xE9; // JMP
			memcpy(&m_ParticleTracerPatchInstructions[1], &jmpOffset, 4);

			DWORD oldProtect;
			if (VirtualProtect((LPVOID)m_ParticleTracerTargetAddress, 5, PAGE_EXECUTE_READWRITE, &oldProtect)) {
				memcpy((LPVOID)m_ParticleTracerTargetAddress, m_ParticleTracerPatchInstructions, 5);
				VirtualProtect((LPVOID)m_ParticleTracerTargetAddress, 5, oldProtect, &oldProtect);
				m_ParticleTracerIsHooked = true;
				
			} else {
				success = false;
			}
		}
		return success;
	}


	bool WeaponTracersChange::InstallHook() {
		bool success = true;
		if (!m_WeaponTracersIsHooked) {
			// spdlog::debug("[WeaponTracersChange]InstallHook: m_WeaponTracersTargetAddress[{}] m_WeaponTracersReturnAddress[{}]", m_WeaponTracersTargetAddress, m_WeaponTracersReturnAddress);
			// 备份原始指令
			memcpy(m_WeaponTracersOriginalInstructions, (LPVOID)m_WeaponTracersTargetAddress, 5);
			
			// 计算跳转偏移
			DWORD weaponTracersHookAddress = (DWORD)WeaponTracersHookHandler;
			DWORD jmpOffset = weaponTracersHookAddress - m_WeaponTracersTargetAddress - 5;
			
			// 构造跳转指令
			m_WeaponTracersPatchInstructions[0] = 0xE9; // JMP
			memcpy(&m_WeaponTracersPatchInstructions[1], &jmpOffset, 4);
			
			// 应用补丁
			DWORD oldProtect;
			if (VirtualProtect((LPVOID)m_WeaponTracersTargetAddress, 5, PAGE_EXECUTE_READWRITE, &oldProtect)) {
				memcpy((LPVOID)m_WeaponTracersTargetAddress, m_WeaponTracersPatchInstructions, 5);
				VirtualProtect((LPVOID)m_WeaponTracersTargetAddress, 5, oldProtect, &oldProtect);
				m_WeaponTracersIsHooked = true;
				
			} else {
				success = false;
			}
			
		}
		return success;
	}


	bool ParticleTracerCallbackHook::RemoveHook() {
		bool success = true;

		if (m_ParticleTracerIsHooked) {
			DWORD oldProtect;
			if (VirtualProtect((LPVOID)m_ParticleTracerTargetAddress, 5, PAGE_EXECUTE_READWRITE, &oldProtect)) {
				memcpy((LPVOID)m_ParticleTracerTargetAddress, m_ParticleTracerOriginalInstructions, 5);
				VirtualProtect((LPVOID)m_ParticleTracerTargetAddress, 5, oldProtect, &oldProtect);
				m_ParticleTracerIsHooked = false;
				
			} else {
				success = false;
			}
			
		}
		return success;
	}

	bool WeaponTracersChange::RemoveHook() {
		bool success = true;

		if (m_WeaponTracersIsHooked) {
			DWORD oldProtect;
			if (VirtualProtect((LPVOID)m_WeaponTracersTargetAddress, 5, PAGE_EXECUTE_READWRITE, &oldProtect)) {
				memcpy((LPVOID)m_WeaponTracersTargetAddress, m_WeaponTracersOriginalInstructions, 5);
				VirtualProtect((LPVOID)m_WeaponTracersTargetAddress, 5, oldProtect, &oldProtect);
				m_WeaponTracersIsHooked = false;
				
			} else {
				success = false;
			}
			
		}
		return success;
	}


	__declspec(naked) void ParticleTracerCallbackHook::ParticleTracerCallbackHandler() {
		
		__asm {

			
			push ebx
	        push ecx
	        push edx
	        push esi
	        push edi

	        movsx ebx, byte ptr [esi+59h]
        	push ebx

			mov ecx, offset F::ParticlekHook
        	call F::ParticleTracerCallbackHook::CheckWeaponTracers
			
			//mov edx, eax
			// add esp, 4

			// 恢复寄存器
			pop edi
	        pop esi
	        pop edx
	        pop ecx
	        pop ebx
			

			push eax


			jmp [g_ParticleTracerTargetAddress]
			
		}
	}


	__declspec(naked) void WeaponTracersChange::WeaponTracersHookHandler() {
		
		__asm {
			
			push ecx
			push edx
			
			

			mov ecx, offset F::WeaponTracersChangeHook
			//mov eax, esi    
			push esi  

			call F::WeaponTracersChange::GetDynamicWeaponTracers
			
			//add esp, 4

			// 恢复寄存�?
			pop edx
			pop ecx     
			
			push eax
			jmp [g_WeaponTracersReturnAddress]
			
		}
	}
}
