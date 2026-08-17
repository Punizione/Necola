#pragma once
#include "../../../sdk/SDK.h"
#include <unordered_map>


class DamageShower {
public:
	DamageShower() = default;
	~DamageShower() = default;

	// Initialize/Cleanup
	void Init();
	void Shutdown();

	// Config persistence (following EngineParticleManager pattern)
	void SaveConfig();
	void LoadConfig();
	void saveToDoc(nlohmann::json& doc);
	void loadFromDoc(const nlohmann::json& doc);

	std::string& getDmgParticle();
	void setDmgParticle(const char* particleName);

	void setMaxDistance(float distance);
	void setDmgDisplayInterval(float interval);

	// RecvProxy hook for m_iHealth
	bool RecvPropDataHook();
	RecvProp* m_pHealthProp = nullptr;

	// Check if entity is visible to local player
	bool IsTargetVisible(C_BaseEntity* pEntity, Vector targetVector);

	// Distance settings (public for access from HookedHealthProxy)
	float minDistance = 30.0f;
	float maxDistance = 500.0f;
	// float maxZoomDistance = 1000.0f; // Used when local player is zoomed (scoped)

	// Per-entity damage display timer (entity index -> last display curtime)
	// Used to limit damage number display frequency per entity (50ms interval)
	std::unordered_map<int, float> entityTimers;
	float dmgDisplayInterval = 0.05f; // 50ms in seconds

	bool hasChange = false;

	void ShowDamage(int amount, Vector srcVector);

private:
	float digitWidth = 3.0f;
    float verticalVariation = 30.0f;

	std::string dmgParticle = "";
};



namespace F { inline DamageShower DMGShower; }
