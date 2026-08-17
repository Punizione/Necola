#include "Vars.h"


void CGlobal_Vars::Load()
{
	inipp::Ini<char> ini;
	std::ifstream is("kpatch.ini");
	ini.parse(is);
	{
		//Necola 1.0
		inipp::extract(ini.sections["Necola"]["openStatuStatistics"], openStatuStatistics);
		inipp::extract(ini.sections["Necola"]["openKillStatistics"], openKillStatistics);
		inipp::extract(ini.sections["Necola"]["useConfigWithStats"], useConfigWithStats);

		//Necola 1.1alpha
		inipp::extract(ini.sections["Necola"]["enableModelPolymorphism"], enableModelPolymorphism);
		inipp::extract(ini.sections["Necola"]["maxValueForPolymorphism"], maxValueForPolymorphism);
		inipp::extract(ini.sections["Necola"]["modelPolymorphismMode"], modelPolymorphismMode);

		//Necola 1.2beta
		inipp::extract(ini.sections["Necola"]["openInspect"], openInspect);
		inipp::extract(ini.sections["Necola"]["inspectKey"], inspectKey);
		inipp::extract(ini.sections["Necola"]["helpingHandRandom"], helpingHandRandom);


		//Necola 1.3
		inipp::extract(ini.sections["Necola"]["shootingParticlesFXChange"], shootingParticlesFXChange);
		inipp::extract(ini.sections["Necola"]["customParticleManifest"], customParticleManifest);
		
		inipp::extract(ini.sections["Necola"]["animSequenceModify"], animSequenceModify);
		inipp::extract(ini.sections["Necola"]["ignoreShotgunSequence"], ignoreShotgunSequence);


		// Necola 1.3.1
		inipp::extract(ini.sections["Necola"]["enableHitMarker"], enableHitMarker);
		inipp::extract(ini.sections["Necola"]["enableDamageShower"], enableDamageShower);
		inipp::extract(ini.sections["Necola"]["enableEntityDisslvor"], enableEntityDisslvor);
		
		// AdsSupport feature
		inipp::extract(ini.sections["AdsSupport"]["enableAdsSupport"], enableAdsSupport);

		inipp::extract(ini.sections["Necola"]["enableHeapSizeHook"], enableHeapSizeHook);

		inipp::extract(ini.sections["Necola"]["injectWaitTime"], injectWaitTime);

	}
}
