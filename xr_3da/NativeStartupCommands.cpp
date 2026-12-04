#include "stdafx.h"
#include "NativeRenderStartup.h"
#include "IGame_Persistent.h"
#include "xr_IOconsole.h"

namespace { bool restoreMenuPending = false; }

void NativeRestoreMenuAfterWorldRequest()
{
    restoreMenuPending = true;
}

void NativeProcessStartupCommands()
{
    if (!restoreMenuPending || !g_pGamePersistent) return;
    restoreMenuPending = false;
    // CApplication processes this before UI updates and before the worker starts.
    // Activating a menu can replace its dialog, so never do it inside that dialog's Update.
    Console->Execute("main_menu on");
    Console->Show();
}
