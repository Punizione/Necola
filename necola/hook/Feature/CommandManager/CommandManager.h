#pragma once
#include "../../../sdk/SDK.h"


class CommandManager {
public:
	void RegistCommand(const char* cmd, FnCommandCallback_t fnCallback, const char* pHelpString);
	void PublicConColorMsg(const Color& clr, const char* msgStr);

private:
	void StaticCommand(void* pThis, const char* cmd, FnCommandCallback_t fnCallback, const char* pHelpString, int flag);

	void InternalConColorMsg(const Color& clr, const char* msgStr);
};



namespace F { inline CommandManager CmdMgr; }
