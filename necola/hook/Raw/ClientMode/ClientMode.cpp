#include "ClientMode.h"
#include "../../Feature/MenuManager/MenuManager.h"
#include <spdlog/spdlog.h>

using namespace Hooks;



bool __fastcall ClientMode::CreateMove::Detour(void* ecx, void* edx, float input_sample_frametime, CUserCmd* cmd)
{
	if (!cmd || !cmd->command_number)
		return Table.Original<FN>(Index)(ecx, edx, input_sample_frametime, cmd);

	
	Table.Original<FN>(Index)(ecx, edx, input_sample_frametime, cmd);
		// I::Prediction->SetLocalViewAngles(cmd->viewangles);

	//uintptr_t _ebp; __asm mov _ebp, ebp;
	//bool* pSendPacket = (bool*)(***(uintptr_t***)_ebp - 0x1D);
	// if(F::MenuMgr.IsVisible()) {
	// 	if(cmd->buttons) {
	// 		spdlog::info("[ClientMode]CreateMove->cmd->button:[{}]", cmd->buttons);
	// 		spdlog::info("[ClientMode]CreateMove->cmd->button:[{}]", cmd->buttons);
	// 		spdlog::info("[ClientMode]CreateMove->cmd->weaponselect:[{}]", cmd->weaponselect);
	// 	}
	// }
	// C_TerrorWeapon* pWeapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
	

	
	return true;
}


void ClientMode::Init()
{
	Table.Init(I::ClientMode);
	// Table.Hook(&CreateMove::Detour, CreateMove::Index);
}
