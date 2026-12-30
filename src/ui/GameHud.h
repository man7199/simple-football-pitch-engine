#pragma once

#include <DirectXMath.h>
#include <string>

struct ImDrawList;
struct ImFont;

namespace ge
{
	class Camera;
	class GameManagerComponent;
	class PlayerComponent;
	struct DrillHudState;

	/**
	 * ScanPass' screens and HUD - the engine port of the UE project's AFootballHUD, drawn with ImGui's
	 * draw lists instead of UE's Canvas. Same layout, sizes and colours (scaled to the window height,
	 * 1080 p = 1), English only.
	 *
	 *   Main menu     title, tagline, START GAME / ENDLESS / FREE PLAY / HOW TO PLAY / EXIT GAME
	 *                 (ENDLESS is an engine addition: the drill with the dead zone behind you)
	 *   How to play   keyboard and mouse diagram with a colour legend
	 *   Playing       crosshair, aim marker (predicted path and where the ball stops), power bar,
	 *                 score and level, lives, the clock while on the ball, result messages, game over
	 *   Position      START GAME and FREE PLAY: a pitch with the 4-3-3; a click on a place starts the game
	 *   Upgrade       cards to choose from (football::RunUpgrades), 1 / 2 / 3 or a click; it comes up by itself
	 *   Confirm exit  Esc while playing: back to the main menu, or keep playing
	 *
	 * The menus pause the game, as in UE. The editor asks GetScreen() to know whether the game has
	 * the mouse (Playing) or the cursor is free (any menu). EXIT GAME leaves play mode.
	 */
	class GameHud
	{
	public:
		enum class Screen
		{
			MainMenu,
			HowToPlay,
			ChoosePosition,
			ChooseUpgrade,
			Playing,
			ConfirmExit
		};

		/** The font for all HUD text (bold Segoe UI when Windows has it). Null: ImGui's default font. */
		void SetFont(ImFont* font) { m_Font = font; }

		/** When play starts: the main menu, or straight into the game. */
		void Reset(bool startInMenu);

		/**
		 * Draws this frame's screen and handles its buttons and the menu keys (Esc, Tab).
		 * keysAllowed: false while an editor text box has the keyboard. paused: the editor's Pause.
		 */
		void Draw(GameManagerComponent& manager, const Camera& camera, bool keysAllowed, bool paused);

		Screen GetScreen() const { return m_Screen; }
		bool IsMenuOpen() const { return m_Screen != Screen::Playing; }

		/** True once after EXIT GAME was clicked: the editor stops play mode. */
		bool ConsumeExitRequest()
		{
			const bool requested = m_ExitRequested;
			m_ExitRequested = false;
			return requested;
		}

	private:
		void SetScreen(Screen screen, GameManagerComponent& manager);

		void DrawMainMenu(GameManagerComponent& manager);
		void DrawHowToPlay(GameManagerComponent& manager);
		void DrawChoosePosition(GameManagerComponent& manager);
		/** START GAME / FREE PLAY: first the position, if the Game Manager asks for one. */
		void StartOrChoosePosition(GameManagerComponent& manager, bool freePlay);
		void DrawConfirmExit(GameManagerComponent& manager);
		void DrawChooseUpgrade(GameManagerComponent& manager, bool keysAllowed);
		void DrawGameplay(const PlayerComponent* player, const DrillHudState& state);
		void DrawKeyboardDiagram(float left, float top, float keySize, float& outWidth, float& outHeight);
		void DrawMouseDiagram(float left, float top, float width, float height);

		void DrawCrosshair();
		void DrawAimMarker(const PlayerComponent& player);
		void DrawPowerBar(const PlayerComponent& player);
		void DrawScore(const DrillHudState& state);
		void DrawLives(const DrillHudState& state);
		void DrawClock(const DrillHudState& state);
		void DrawZoneGap(const DrillHudState& state);
		void DrawResultMessage(const DrillHudState& state);
		void DrawGameOver(const DrillHudState& state);

		// ---- Drawing helpers (AFootballHUD's), in pixels from the window's top left ----
		bool DrawButton(const char* label, float centerX, float y, float width, float height, bool enabled = true, float labelSize = 1.2f);
		void DrawRect(unsigned color, float x, float y, float width, float height);
		void DrawOutline(float x, float y, float width, float height, float thickness, unsigned color);
		void DrawBar(float x, float y, float width, float height, float fraction, unsigned fillColor, unsigned backColor);
		void DrawLabel(const std::string& text, unsigned color, float x, float y, float pixelSize);
		float DrawCenteredText(const std::string& text, unsigned color, float centerX, float y, float pixelSize);
		float DrawRightAlignedText(const std::string& text, unsigned color, float rightX, float y, float pixelSize);
		/** Left-aligned, broken into lines no wider than width. */
		void DrawWrappedText(const std::string& text, unsigned color, float x, float y, float width, float pixelSize);
		float MeasureWidth(const std::string& text, float pixelSize) const;
		/** World point to window pixels with this frame's camera. False when it is behind the camera. */
		bool Project(const DirectX::XMFLOAT3& world, float& outX, float& outY) const;

		/** UE's TextSize: the window's scale times the HUD's text scale times a size. */
		float TextSize(float size = 1.f) const { return m_UiScale * kTextScale * size; }
		// Stand-ins for UE's small, medium and large engine fonts: pixel heights that TextSize scales.
		float SmallFont(float scale) const { return 13.f * scale; }
		float MediumFont(float scale) const { return 15.f * scale; }
		float LargeFont(float scale) const { return 20.f * scale; }

		static constexpr float kTextScale = 1.4f;

		ImFont* m_Font = nullptr;
		ImDrawList* m_Draw = nullptr;
		Screen m_Screen = Screen::MainMenu;
		double m_ScreenOpened = 0.0;		// ImGui's clock when it was opened
		bool m_ExitRequested = false;
		bool m_PositionForFreePlay = false;	// what the position screen starts

		// This frame.
		const Camera* m_Camera = nullptr;
		float m_Left = 0.f;
		float m_Top = 0.f;
		float m_Width = 1.f;
		float m_Height = 1.f;
		float m_UiScale = 1.f;
		float m_MouseX = 0.f;
		float m_MouseY = 0.f;
		bool m_MouseValid = false;
		bool m_MouseClicked = false;
	};
}
