#pragma once

#include "../../../sdk/SDK.h"

#include <array>

class ViewModelAddonEditor;

class ViewModelAddonEditorInput {
public:
	void BeginSession();
	void EndSession();
	void UpdateGameplayCursorRestore();
	void ForceGameplayCursorRestore();
	bool HandleKeyEvent(ViewModelAddonEditor& editor,
		int eventCode, int keyNum, const char* binding);
	void UpdatePointer(ViewModelAddonEditor& editor);
	bool IsCaptured(int keyNum) const;

private:
	char TranslateCharacter(int keyNum) const;
	bool InRange(int keyNum) const;
	void RestoreSurfaceCursor();
	bool RestoreGameplayCursor();

	std::array<bool, BUTTON_CODE_COUNT> m_captured{};
	bool m_active = false;
	bool m_shiftDown = false;
	bool m_leftDown = false;
	bool m_rightDown = false;
	bool m_ignoreLeftUntilRelease = false;
	bool m_ignoreRightUntilRelease = false;
	bool m_gameplayCursorRestorePending = false;
	bool m_clientMouseDeactivated = false;
	bool m_surfaceCursorAlwaysVisiblePushed = false;
	bool m_restoreWaitLogged = false;
	int m_savedCursorX = 0;
	int m_savedCursorY = 0;
	int m_lastCursorX = 0;
	int m_lastCursorY = 0;
};

namespace F { inline ViewModelAddonEditorInput ViewModelAddonEditorInputMgr; }
