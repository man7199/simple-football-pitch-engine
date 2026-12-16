#include "App.h"
#include "game/ScanPassGame.h"

#include <Windows.h>

int WINAPI wWinMain(_In_ HINSTANCE, _In_opt_ HINSTANCE, _In_ LPWSTR, _In_ int)
{
	// The engine runs one game: ScanPass. The game outlives the App.
	ge::ScanPassGame game;
	ge::App app;
	if (!app.Initialize(game))
	{
		MessageBoxW(nullptr, L"Start-up failed. See log.txt next to the game (an exported game), or the Output window in Visual Studio.", L"grassengine", MB_OK | MB_ICONERROR);
		app.Shutdown();
		return 1;
	}

	app.Run();
	app.Shutdown();
	return 0;
}
