#include "ViewModelAddonEditorInput.h"

#include "ViewModelAddonEditor.h"
#include "../InputManager/InputManager.h"
#include "../../Vars.h"
#include "../../../sdk/SDK.h"

#include <spdlog/spdlog.h>

#include <algorithm>

bool ViewModelAddonEditorInput::InRange(int keyNum) const {
	return keyNum >= KEY_FIRST && keyNum < BUTTON_CODE_LAST
		&& static_cast<std::size_t>(keyNum) < m_captured.size();
}

void ViewModelAddonEditorInput::BeginSession() {
	EndSession();
	// Finish any pending ownership pair before a new session can replace its
	// bookkeeping. This is normally a no-op, but keeps programmatic reopen paths
	// from carrying client or Surface cursor ownership into the next session.
	ForceGameplayCursorRestore();
	if(!I::MatSystemSurface) return;
	m_gameplayCursorRestorePending = false;
	m_restoreWaitLogged = false;
	m_captured.fill(false);
	I::MatSystemSurface->SurfaceGetCursorPos(m_savedCursorX, m_savedCursorY);
	m_lastCursorX = m_savedCursorX;
	m_lastCursorY = m_savedCursorY;
	m_leftDown = false;
	m_rightDown = false;
	m_ignoreLeftUntilRelease = G::InputManagerI.IsKeyDown(VK_LBUTTON);
	m_ignoreRightUntilRelease = G::InputManagerI.IsKeyDown(VK_RBUTTON);
	G::InputManagerI.ConsumeMouseWheelDelta();
	// Keep the client input state machine symmetric with the Surface cursor
	// ownership below. Without this transition, IN_ActivateMouse() can treat
	// the gameplay mouse as already active and skip the actual recapture.
	m_clientMouseDeactivated = I::BaseClient != nullptr;
	if(m_clientMouseDeactivated) I::BaseClient->IN_DeactivateMouse();
	I::MatSystemSurface->UnlockCursor();
	I::MatSystemSurface->SetCursorAlwaysVisible(true);
	m_surfaceCursorAlwaysVisiblePushed = true;
	m_active = true;
	if(G::Vars.viewModelAddonLog) {
		spdlog::info("[ViewModelAddonEditorInput] editor cursor acquired: "
			"clientMouseDeactivated={}, surfaceVisibilityPushed={}, savedCursor=({}, {})",
			m_clientMouseDeactivated, m_surfaceCursorAlwaysVisiblePushed,
			m_savedCursorX, m_savedCursorY);
	}
}

void ViewModelAddonEditorInput::EndSession() {
	if(!m_active) return;
	RestoreSurfaceCursor();
	// Mouse-driven buttons close the editor on their press edge. The later
	// Windows/VGUI release edge can overwrite this immediate cursor restore,
	// so reapply it after all editor mouse buttons have physically released.
	m_gameplayCursorRestorePending = true;
	m_restoreWaitLogged = false;
	if(G::Vars.viewModelAddonLog) {
		spdlog::info("[ViewModelAddonEditorInput] gameplay cursor restore queued: "
			"clientMouseDeactivated={}, leftDown={}, rightDown={}",
			m_clientMouseDeactivated,
			G::InputManagerI.IsKeyDown(VK_LBUTTON),
			G::InputManagerI.IsKeyDown(VK_RBUTTON));
	}
	m_captured.fill(false);
	m_shiftDown = false;
	m_leftDown = false;
	m_rightDown = false;
	m_ignoreLeftUntilRelease = false;
	m_ignoreRightUntilRelease = false;
	G::InputManagerI.ConsumeMouseWheelDelta();
	m_active = false;
}

void ViewModelAddonEditorInput::RestoreSurfaceCursor() {
	if(I::MatSystemSurface) {
		I::MatSystemSurface->SurfaceSetCursorPos(m_savedCursorX, m_savedCursorY);
		// Retail vguimatsurface implements SetCursorAlwaysVisible as a
		// dc_alwaysvisible_push/pop pair, not as an idempotent setter. Balance
		// exactly the single push owned by this editor session even though this
		// restore function can run both immediately and after button release.
		if(m_surfaceCursorAlwaysVisiblePushed) {
			I::MatSystemSurface->SetCursorAlwaysVisible(false);
			m_surfaceCursorAlwaysVisiblePushed = false;
			if(G::Vars.viewModelAddonLog) {
				spdlog::info("[ViewModelAddonEditorInput] Surface always-visible "
					"override released");
			}
		}
		I::MatSystemSurface->LockCursor();
		I::MatSystemSurface->CalculateMouseVisible();
		I::MatSystemSurface->SetCursor(VGUI_CURSOR_NONE);
	}
}

bool ViewModelAddonEditorInput::RestoreGameplayCursor() {
	RestoreSurfaceCursor();
	// IBaseClientDLL owns the gameplay mouse lifecycle. Surface cursor state
	// alone is insufficient after an editor-owned VGUI interaction. Reactivate
	// only when this editor session performed the matching deactivation.
	bool reactivated = false;
	if(m_clientMouseDeactivated) {
		if(I::BaseClient) {
			I::BaseClient->IN_ActivateMouse();
			reactivated = true;
		}
		m_clientMouseDeactivated = false;
	}
	return reactivated;
}

void ViewModelAddonEditorInput::UpdateGameplayCursorRestore() {
	if(!m_gameplayCursorRestorePending || m_active) return;
	const bool leftDown = G::InputManagerI.IsKeyDown(VK_LBUTTON);
	const bool rightDown = G::InputManagerI.IsKeyDown(VK_RBUTTON);
	if(leftDown || rightDown) {
		if(!m_restoreWaitLogged && G::Vars.viewModelAddonLog) {
			spdlog::info("[ViewModelAddonEditorInput] gameplay cursor restore waiting "
				"for mouse release: leftDown={}, rightDown={}", leftDown, rightDown);
			m_restoreWaitLogged = true;
		}
		return;
	}
	const bool clientMouseReactivated = RestoreGameplayCursor();
	m_gameplayCursorRestorePending = false;
	m_restoreWaitLogged = false;
	if(G::Vars.viewModelAddonLog)
		spdlog::info("[ViewModelAddonEditorInput] gameplay cursor restore completed: "
			"clientMouseReactivated={}", clientMouseReactivated);
}

void ViewModelAddonEditorInput::ForceGameplayCursorRestore() {
	if(!m_gameplayCursorRestorePending && !m_active) return;
	const bool clientMouseReactivated = RestoreGameplayCursor();
	m_gameplayCursorRestorePending = false;
	m_restoreWaitLogged = false;
	if(G::Vars.viewModelAddonLog) {
		spdlog::info("[ViewModelAddonEditorInput] gameplay cursor restore forced: "
			"clientMouseReactivated={}", clientMouseReactivated);
	}
}

bool ViewModelAddonEditorInput::IsCaptured(int keyNum) const {
	return InRange(keyNum) && m_captured[static_cast<std::size_t>(keyNum)];
}

char ViewModelAddonEditorInput::TranslateCharacter(int keyNum) const {
	if(keyNum >= KEY_A && keyNum <= KEY_Z) {
		const char base = static_cast<char>('a' + keyNum - KEY_A);
		return m_shiftDown ? static_cast<char>(base - 'a' + 'A') : base;
	}
	if(keyNum >= KEY_0 && keyNum <= KEY_9)
		return static_cast<char>('0' + keyNum - KEY_0);
	if(keyNum >= KEY_PAD_0 && keyNum <= KEY_PAD_9)
		return static_cast<char>('0' + keyNum - KEY_PAD_0);
	if(keyNum == KEY_PERIOD || keyNum == KEY_PAD_DECIMAL) return '.';
	if(keyNum == KEY_MINUS || keyNum == KEY_PAD_MINUS) return m_shiftDown ? '_' : '-';
	return '\0';
}

bool ViewModelAddonEditorInput::HandleKeyEvent(ViewModelAddonEditor& editor,
		int eventCode, int keyNum, const char*) {
	if(!m_active || !InRange(keyNum)) return false;
	const std::size_t index = static_cast<std::size_t>(keyNum);
	// Once the VGUI cursor is active, mouse messages can be consumed before
	// IBaseClientDLL::IN_KeyEvent sees them. Window-message state is therefore
	// the authoritative mouse source; this branch only prevents any duplicate
	// client input that still reaches IN_KeyEvent from leaking into gameplay.
	if(keyNum == MOUSE_LEFT || keyNum == MOUSE_RIGHT) {
		if(eventCode == 1) {
			m_captured[index] = true;
			return true;
		}
		if(eventCode == 0 && m_captured[index]) {
			m_captured[index] = false;
			return true;
		}
		return false;
	}
	if(keyNum == MOUSE_WHEEL_UP || keyNum == MOUSE_WHEEL_DOWN)
		return eventCode == 1;
	if(eventCode == 0) {
		if(!m_captured[index]) return false;
		m_captured[index] = false;
		if(keyNum == KEY_LSHIFT || keyNum == KEY_RSHIFT) {
			m_shiftDown = m_captured[static_cast<std::size_t>(KEY_LSHIFT)]
				|| m_captured[static_cast<std::size_t>(KEY_RSHIFT)];
		}
		return true;
	}
	if(eventCode != 1) return true;
	m_captured[index] = true;

	if(keyNum == KEY_LSHIFT || keyNum == KEY_RSHIFT) {
		m_shiftDown = true;
		return true;
	}
	if(keyNum == KEY_ESCAPE) {
		editor.Escape();
		return true;
	}
	if(keyNum == KEY_ENTER || keyNum == KEY_PAD_ENTER) {
		editor.ActivateFocusedList();
		return true;
	}
	if(keyNum == KEY_UP || keyNum == KEY_DOWN) {
		editor.NavigateFocusedList(keyNum == KEY_UP ? -1 : 1);
		return true;
	}
	if(keyNum == KEY_BACKSPACE || keyNum == KEY_DELETE) {
		editor.EraseFocusedCharacter(keyNum == KEY_DELETE);
		return true;
	}
	const char character = TranslateCharacter(keyNum);
	if(character) editor.AppendFocusedCharacter(character);
	return true;
}

void ViewModelAddonEditorInput::UpdatePointer(ViewModelAddonEditor& editor) {
	if(!m_active || !I::MatSystemSurface) return;
	// The game can re-lock the cursor every frame, so keep the editor cursor
	// unlocked while active. Do not repeat SetCursorAlwaysVisible(true) here:
	// the retail implementation increments a global push/pop counter per call.
	I::MatSystemSurface->UnlockCursor();
	int x = 0, y = 0;
	I::MatSystemSurface->SurfaceGetCursorPos(x, y);

	const bool physicalLeftDown = G::InputManagerI.IsKeyDown(VK_LBUTTON);
	const bool physicalRightDown = G::InputManagerI.IsKeyDown(VK_RBUTTON);
	if(m_ignoreLeftUntilRelease) {
		if(!physicalLeftDown) m_ignoreLeftUntilRelease = false;
	} else if(physicalLeftDown != m_leftDown) {
		m_leftDown = physicalLeftDown;
		if(m_leftDown) editor.PointerPressed(0, x, y);
		else editor.PointerReleased(0);
	}
	if(m_ignoreRightUntilRelease) {
		if(!physicalRightDown) m_ignoreRightUntilRelease = false;
	} else if(physicalRightDown != m_rightDown) {
		m_rightDown = physicalRightDown;
		if(m_rightDown) editor.PointerPressed(1, x, y);
		else editor.PointerReleased(1);
	}

	const int deltaX = x - m_lastCursorX;
	const int deltaY = y - m_lastCursorY;
	if(deltaX || deltaY) {
		if(m_leftDown) editor.PointerDragged(0, deltaX, deltaY);
		else if(m_rightDown) editor.PointerDragged(1, deltaX, deltaY);
	}
	const int wheelDelta = G::InputManagerI.ConsumeMouseWheelDelta();
	if(wheelDelta != 0) {
		const int wheelSteps = wheelDelta / WHEEL_DELTA;
		editor.PointerWheel(wheelSteps != 0
			? wheelSteps : (wheelDelta > 0 ? 1 : -1), x, y);
	}
	m_lastCursorX = x;
	m_lastCursorY = y;
}
