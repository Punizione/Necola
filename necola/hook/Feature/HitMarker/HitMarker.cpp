#include "HitMarker.h"
#include "../../Vars.h"
#include <spdlog/spdlog.h>


void HitMarker::Init() {
	if (!I::GameEventManager) {
		spdlog::error("[HitMarker] GameEventManager not initialized");
		return;
	}

	if (!isListenerRegistered) {
		I::GameEventManager->AddListener(this, "player_hurt", false);
		I::GameEventManager->AddListener(this, "infected_hurt", false);
		isListenerRegistered = true;
		spdlog::info("[HitMarker] Event listeners registered for player_hurt and infected_hurt");
	}
}

void HitMarker::Shutdown() {
	if (I::GameEventManager && isListenerRegistered) {
		I::GameEventManager->RemoveListener(this);
		isListenerRegistered = false;
		spdlog::info("[HitMarker] Event listeners unregistered");
	}
}

void HitMarker::FireGameEvent(IGameEvent *event) {
	if (!event) {
		return;
	}

	const char* name = event->GetName();
	if (strcmp("player_hurt", name) == 0) {
		HandlePlayerHurt(event);
	} else if (strcmp("infected_hurt", name) == 0) {
		HandleInfectedHurt(event);
	}
}

void HitMarker::HandlePlayerHurt(IGameEvent *event) {
	int iLocal = I::EngineClient->GetLocalPlayer();
	C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(iLocal)->As<C_TerrorPlayer*>();
	if (!pLocal || pLocal->deadflag()) {
		return;
	}

	int attacker = event->GetInt("attacker");
	if (attacker == 0 || I::EngineClient->GetPlayerForUserID(attacker) != iLocal) {
		return;
	}

	// 检查当前武器是否支持Tracer
	C_TerrorWeapon* pWeapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
	if (!pWeapon || !G::Util.isTracerChangerSupport(pWeapon->GetClientClass()->m_ClassID)) {
		return;
	}

	ShowHitMarker(pLocal->EyePosition());
}

void HitMarker::HandleInfectedHurt(IGameEvent *event) {
	int iLocal = I::EngineClient->GetLocalPlayer();
	C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(iLocal)->As<C_TerrorPlayer*>();
	if (!pLocal || pLocal->deadflag()) {
		return;
	}

	int attacker = event->GetInt("attacker");
	if (attacker == 0 || I::EngineClient->GetPlayerForUserID(attacker) != iLocal) {
		return;
	}

	// 检查当前武器是否支持Tracer
	C_TerrorWeapon* pWeapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
	if (!pWeapon || !G::Util.isTracerChangerSupport(pWeapon->GetClientClass()->m_ClassID)) {
		return;
	}

	ShowHitMarker(pLocal->EyePosition());
}

std::string& HitMarker::getHitMarkerParticle() {
	return hitMarkerParticle;
}

void HitMarker::setHitMarkerParticle(const char* particleName) {
	hitMarkerParticle = std::string(particleName);
}

void HitMarker::ShowHitMarker(Vector screenCenterPos) {
	if(hitMarkerParticle.empty()) {
		return;
	}
	
	// 获取玩家视角角度
	Vector viewAngle;
	I::EngineClient->GetViewAngles(viewAngle);
	
	// 使用AngleVectors获取方向向量
	Vector forward;
	U::Math.AngleVectors(viewAngle, &forward);
	
	// 在准心位置前方一定距离处生成粒子
	float hitMarkerDistance = 50.0f;
	Vector hitMarkerPos = screenCenterPos + forward * hitMarkerDistance;
	
	// 生成粒子
	F::ParticleMgr.CreateFreeParticle(hitMarkerParticle.c_str(), hitMarkerPos, viewAngle);
}
