#pragma once


#include "Raw/BaseClient/BaseClient.h"
#include "Raw/ClientMode/ClientMode.h"
#include "Raw/GameEventManager/GameEventManager.h"
#include "Raw/EngineVGui/EngineVGui.h"


#include "Raw/MDLCache/MDLCache.h"
#include "Raw/BaseCombatWeapon/BaseCombatWeapon.h"
#include "Raw/TerrorMeleeWeapon/TerrorMeleeWeapon.h"
#include "Raw/CClientTools/CClientTools.h"

#include "Raw/EngineSound/EngineSound.h"

#include "Raw/ParticleSystemMgr/ParticleSystemMgr.h"

#include "Raw/BaseAnimating/BaseAnimating.h"
#include "Raw/BaseEntity/BaseEntity.h"
#include "Raw/BasePlayer/BasePlayer.h"
#include "Raw/ModelRender/ModelRender.h"

// #include "Raw/ActivityList/ActivityList.h"

// #include "Raw/ConVarProxy/ConVarProxy.h"

#include "Raw/SoundEmitterSystem/SoundEmitterSystem.h"

// #include "Raw/TEEffectDispatch/TEEffectDispatch.h"


// #include "Raw/CModelInfo/CModelInfo.h"
// #include "Raw/CEngineClient/CEngineClient.h"

class CGlobal_Hooks
{
public:
	void Init();
	void undo();
};

namespace G { inline CGlobal_Hooks Hooks; }
