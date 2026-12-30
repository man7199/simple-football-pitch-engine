#include "ui/GameHud.h"

#include "game/SoundEvents.h"
#include "game/DeadZoneComponent.h"
#include "game/Formation.h"
#include "game/GameManager.h"
#include "game/PlayerComponent.h"
#include "game/Upgrades.h"
#include "render/Camera.h"

#include "imgui.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <vector>

using namespace DirectX;

namespace ge
{
	namespace
	{
		// AFootballHUD's layout, in pixels at 1080 p.
		constexpr float kMargin = 28.f;
		constexpr float kCrosshairGap = 5.f;
		constexpr float kCrosshairArm = 9.f;
		constexpr float kCrosshairThickness = 2.f;
		constexpr float kPowerBarWidth = 280.f;
		constexpr float kPowerBarHeight = 18.f;
		constexpr float kPowerBarBottom = 70.f;
		constexpr float kLifeSize = 30.f;
		constexpr float kLifeGap = 10.f;
		constexpr float kClockBarWidth = 200.f;
		constexpr float kClockBarHeight = 10.f;
		constexpr int kAimRingSegments = 20;
		constexpr float kAimMarkerRadius = 55.f;	// cm

		/**
		 * UE's Canvas takes linear colours and shows them gamma corrected. ImGui takes the bytes as they
		 * are shown, so the same FLinearColor values go through the gamma curve here.
		 */
		ImU32 Linear(float r, float g, float b, float a = 1.f)
		{
			auto channel = [](float c) { return (int)std::lround(std::pow(std::clamp(c, 0.f, 1.f), 1.f / 2.2f) * 255.f); };
			return IM_COL32(channel(r), channel(g), channel(b), (int)std::lround(std::clamp(a, 0.f, 1.f) * 255.f));
		}

		const ImU32 kWhite = Linear(1.f, 1.f, 1.f, 1.f);
		const ImU32 kPanelColor = Linear(0.f, 0.f, 0.f, 0.55f);
		const ImU32 kBarBackColor = Linear(0.f, 0.f, 0.f, 0.45f);
		const ImU32 kTextColor = Linear(1.f, 1.f, 1.f, 0.9f);
		const ImU32 kDimTextColor = Linear(1.f, 1.f, 1.f, 0.6f);
		const ImU32 kLifeColor = Linear(1.f, 0.3f, 0.3f, 0.95f);
		const ImU32 kLostLifeColor = Linear(0.02f, 0.06f, 0.12f, 0.55f);
		const ImU32 kCornerTextColor = Linear(0.02f, 0.06f, 0.14f, 1.f);
		const ImU32 kCornerDimTextColor = Linear(0.02f, 0.06f, 0.14f, 0.8f);
		const ImU32 kCrosshairColor = Linear(1.f, 1.f, 1.f, 0.85f);
		const float kAimMarkerColor[4] = { 0.35f, 0.95f, 1.f, 0.9f };

		const char* const kStageNames[] = { "Beginner", "Amateur", "Semi-Pro", "Professional", "Championship" };

		std::string GetStageName(int level, bool endless)
		{
			const std::string name = kStageNames[std::clamp(level, 0, 4)];
			return endless ? name + " (endless)" : name;
		}

		std::string GetDrillMessage(DrillMessage message, int livesLeftToShow)
		{
			std::string text;
			switch (message)
			{
			case DrillMessage::Go: text = "Go!"; break;
			case DrillMessage::TooSlow: text = "Too slow!"; break;
			case DrillMessage::Intercepted: text = "Intercepted!"; break;
			case DrillMessage::NobodyGotIt: text = "Nobody got it."; break;
			case DrillMessage::PassCompleted: text = "Pass completed!"; break;
			case DrillMessage::CaughtByZone: text = "Caught by the dead zone!"; break;
			case DrillMessage::Tackled: text = "Tackled!"; break;
			case DrillMessage::TackledFromBehind: text = "Tackled from behind! Check your shoulder."; break;
			case DrillMessage::Stolen: text = "Stolen from behind! Check your shoulder."; break;
			default: return {};
			}
			if (livesLeftToShow == 1)
			{
				return text + "   (1 life left)";
			}
			if (livesLeftToShow > 1)
			{
				return text + "   (" + std::to_string(livesLeftToShow) + " lives left)";
			}
			return text;
		}

		// ---- How to play: the keyboard diagram ----
		enum class KeyUse
		{
			None,
			Move,
			Scan,
			Restart,
			Menu,
			Dash,
			Upgrade
		};

		struct DiagramKey
		{
			const char* Label;
			float Width;	// in key widths
			KeyUse Use;
		};

		ImU32 GetKeyUseColor(KeyUse use)
		{
			switch (use)
			{
			case KeyUse::Move: return Linear(0.25f, 0.8f, 0.35f, 0.95f);
			case KeyUse::Scan: return Linear(0.2f, 0.7f, 0.95f, 0.95f);
			case KeyUse::Restart: return Linear(0.95f, 0.75f, 0.2f, 0.95f);
			case KeyUse::Menu: return Linear(0.9f, 0.35f, 0.3f, 0.95f);
			case KeyUse::Dash: return Linear(0.75f, 0.45f, 0.95f, 0.95f);
			case KeyUse::Upgrade: return Linear(0.2f, 0.85f, 0.65f, 0.95f);
			default: return Linear(1.f, 1.f, 1.f, 0.07f);
			}
		}

		const ImU32 kKickColor = Linear(0.95f, 0.5f, 0.2f, 0.95f);
		const ImU32 kFakeColor = Linear(0.95f, 0.45f, 0.75f, 0.95f);

		const DiagramKey kKeyRow0[] = { { "Esc", 1.f, KeyUse::Menu }, { "1", 1.f, KeyUse::Upgrade }, { "2", 1.f, KeyUse::Upgrade }, { "3", 1.f, KeyUse::Upgrade }, { "4", 1.f, KeyUse::None }, { "5", 1.f, KeyUse::None }, { "6", 1.f, KeyUse::None }, { "7", 1.f, KeyUse::None } };
		const DiagramKey kKeyRow1[] = { { "Tab", 1.5f, KeyUse::None }, { "Q", 1.f, KeyUse::Scan }, { "W", 1.f, KeyUse::Move }, { "E", 1.f, KeyUse::Scan }, { "R", 1.f, KeyUse::Restart }, { "T", 1.f, KeyUse::None }, { "Y", 1.f, KeyUse::None }, { "U", 1.f, KeyUse::None } };
		const DiagramKey kKeyRow2[] = { { "Caps", 1.8f, KeyUse::None }, { "A", 1.f, KeyUse::Move }, { "S", 1.f, KeyUse::Move }, { "D", 1.f, KeyUse::Move }, { "F", 1.f, KeyUse::None }, { "G", 1.f, KeyUse::None }, { "H", 1.f, KeyUse::None }, { "J", 1.f, KeyUse::None } };
		const DiagramKey kKeyRow3[] = { { "Shift", 2.3f, KeyUse::None }, { "Z", 1.f, KeyUse::None }, { "X", 1.f, KeyUse::None }, { "C", 1.f, KeyUse::None }, { "V", 1.f, KeyUse::None }, { "B", 1.f, KeyUse::None }, { "N", 1.f, KeyUse::None } };
		const DiagramKey kKeyRow4[] = { { "Ctrl", 1.5f, KeyUse::None }, { "Alt", 1.3f, KeyUse::None }, { "Space", 5.6f, KeyUse::Dash } };

		struct DiagramRow
		{
			const DiagramKey* Keys;
			int Count;
		};

		// ---- Upgrades: what a card is about, and its colour (the keys' above, where there is one) ----
		constexpr double kCardDelay = 0.4;	// s: a click or key from the game before must not pick a card

		struct CardLook
		{
			const char* Name;
			float Color[3];
		};

		const CardLook& GetCardLook(football::UpgradeGroup group)
		{
			static const CardLook kLooks[] = {
				{ "Kick", { 0.95f, 0.5f, 0.2f } },
				{ "Running", { 0.25f, 0.8f, 0.35f } },
				{ "Dash", { 0.75f, 0.45f, 0.95f } },
				{ "Looking", { 0.2f, 0.7f, 0.95f } },
				{ "Team-mates", { 0.2f, 0.42f, 1.f } },
				{ "Opponents", { 0.95f, 0.22f, 0.18f } },
				{ "Time", { 0.95f, 0.75f, 0.2f } },
			};
			return kLooks[std::clamp((int)group, 0, (int)std::size(kLooks) - 1)];
		}
	}

	// ---------------------------------------------------------------------------------------------
	// Screens
	// ---------------------------------------------------------------------------------------------

	void GameHud::Reset(bool startInMenu)
	{
		m_Screen = startInMenu ? Screen::MainMenu : Screen::Playing;
		m_ScreenOpened = 0.0;
		m_ExitRequested = false;
	}

	void GameHud::SetScreen(Screen screen, GameManagerComponent& manager)
	{
		m_Screen = screen;
		m_ScreenOpened = ImGui::GetTime();
		if (screen == Screen::Playing)
		{
			// The click that closed the menu must not turn into a kick.
			if (PlayerComponent* player = manager.GetPlayer())
			{
				player->IgnoreKickUntilReleased();
			}
			ImGui::SetWindowFocus(nullptr);	// no editor box keeps the keyboard
		}
	}

	void GameHud::Draw(GameManagerComponent& manager, const Camera& camera, bool keysAllowed, bool paused)
	{
		const ImGuiViewport* viewport = ImGui::GetMainViewport();
		const ImGuiIO& io = ImGui::GetIO();
		m_Draw = ImGui::GetBackgroundDrawList();	// behind the editor's panels, over the 3D view
		m_Camera = &camera;
		m_Left = viewport->Pos.x;
		m_Top = viewport->Pos.y;
		m_Width = std::max(viewport->Size.x, 1.f);
		m_Height = std::max(viewport->Size.y, 1.f);
		m_UiScale = std::max(m_Height / 1080.f, 0.5f);

		// An upgrade to choose: the cards come up by themselves (and the game waits, as in any menu).
		if (m_Screen == Screen::Playing && manager.IsReady() && !manager.GetRunUpgrades().GetCards().empty())
		{
			SetScreen(Screen::ChooseUpgrade, manager);
		}

		// The cursor is only there while a menu is open; clicks on an editor panel are the panel's.
		m_MouseValid = m_Screen != Screen::Playing && ImGui::IsMousePosValid() && !io.WantCaptureMouse;
		m_MouseX = io.MousePos.x - m_Left;
		m_MouseY = io.MousePos.y - m_Top;
		m_MouseClicked = m_MouseValid && ImGui::IsMouseClicked(ImGuiMouseButton_Left, false);
		// Esc only. (The UE HUD also took Tab; in the engine Tab hides and shows the editor.)
		const bool menuKeyPressed = keysAllowed && ImGui::IsKeyPressed(ImGuiKey_Escape, false);

		const PlayerComponent* player = manager.GetPlayer();
		static const DrillHudState kNoDrill;
		const DrillHudState& state = manager.IsReady() ? manager.GetHudState() : kNoDrill;

		switch (m_Screen)
		{
		case Screen::Playing:
			DrawGameplay(player, state);
			if (paused)
			{
				DrawCenteredText("PAUSED", kWhite, m_Width * 0.5f, m_Height * 0.4f, LargeFont(TextSize(1.5f)));
			}
			if (menuKeyPressed && manager.IsReady())
			{
				SetScreen(Screen::ConfirmExit, manager);
			}
			break;

		case Screen::ConfirmExit:
			DrawGameplay(nullptr, state);
			DrawConfirmExit(manager);
			if (menuKeyPressed && m_Screen == Screen::ConfirmExit)
			{
				SetScreen(Screen::Playing, manager);	// the same key closes the question again
			}
			break;

		case Screen::ChooseUpgrade:
		{
			DrillHudState behind = state;
			behind.ResultMessageTimeLeft = 0.f;	// "Pass completed!" stands still with the game, right where the title goes
			DrawGameplay(nullptr, behind);
			DrawChooseUpgrade(manager, keysAllowed);
			if (menuKeyPressed && m_Screen == Screen::ChooseUpgrade)
			{
				SetScreen(Screen::ConfirmExit, manager);	// KEEP PLAYING brings the cards back
			}
			break;
		}

		case Screen::MainMenu:
			DrawMainMenu(manager);
			break;

		case Screen::HowToPlay:
			DrawHowToPlay(manager);
			if (menuKeyPressed && m_Screen == Screen::HowToPlay)
			{
				SetScreen(Screen::MainMenu, manager);
			}
			break;

		case Screen::ChoosePosition:
			DrawChoosePosition(manager);
			if (menuKeyPressed && m_Screen == Screen::ChoosePosition)
			{
				SetScreen(Screen::MainMenu, manager);
			}
			break;
		}
		m_Draw = nullptr;
	}

	void GameHud::DrawMainMenu(GameManagerComponent& manager)
	{
		const float centerX = m_Width * 0.5f;

		// The paused pitch stays visible behind a dark veil.
		DrawRect(Linear(0.f, 0.02f, 0.f, 0.72f), 0.f, 0.f, m_Width, m_Height);

		// Laid out upwards from the buttons, so the tagline always sits between the title and the buttons.
		// 40% of the height (the UE menu used 46% for four buttons and 40% once it had five).
		const float buttonsTop = m_Height * 0.40f;

		const std::string tagline = "A football training game focused on scanning and possession";
		float taglineSize = MediumFont(TextSize(1.1f));
		const float taglineWidth = MeasureWidth(tagline, taglineSize);
		if (taglineWidth > m_Width * 0.9f && taglineWidth > 0.f)
		{
			taglineSize *= m_Width * 0.9f / taglineWidth;	// too wide for the window: shrink it to fit
		}
		const float taglineHeight = std::max(taglineSize, 20.f * m_UiScale);
		const float taglineY = buttonsTop - 48.f * m_UiScale - taglineHeight;

		const float titleSize = LargeFont(TextSize(2.6f));
		const float titleHeight = std::max(titleSize, 40.f * m_UiScale);
		const float titleY = std::max(taglineY - 12.f * m_UiScale - titleHeight, kMargin * m_UiScale);

		DrawCenteredText("ScanPass", kWhite, centerX, titleY, titleSize);
		DrawCenteredText(tagline, Linear(0.75f, 0.95f, 0.8f, 0.95f), centerX, taglineY, taglineSize);

		const float buttonWidth = 300.f * m_UiScale * kTextScale;
		const float buttonHeight = 56.f * m_UiScale * kTextScale;
		const float buttonGap = 22.f * m_UiScale;
		float y = buttonsTop;

		const bool canStart = manager.IsReady();

		if (DrawButton("START GAME", centerX, y, buttonWidth, buttonHeight, canStart))
		{
			StartOrChoosePosition(manager, false);
			return;
		}
		y += buttonHeight + buttonGap;

		// ENDLESS needs a Dead Zone object in the Game Manager's slot.
		const bool canEndless = canStart && manager.GetDeadZone() != nullptr;
		if (DrawButton("ENDLESS", centerX, y, buttonWidth, buttonHeight, canEndless))
		{
			manager.StartEndless();
			SetScreen(Screen::Playing, manager);
			return;
		}
		y += buttonHeight + buttonGap;

		if (DrawButton("FREE PLAY", centerX, y, buttonWidth, buttonHeight, canStart))
		{
			StartOrChoosePosition(manager, true);
			return;
		}
		y += buttonHeight + buttonGap;

		if (DrawButton("HOW TO PLAY", centerX, y, buttonWidth, buttonHeight))
		{
			SetScreen(Screen::HowToPlay, manager);
			return;
		}
		y += buttonHeight + buttonGap;

		// In the engine the game runs inside the editor, so leaving it goes back there; an exported game
		// (File > Export game...) quits.
		if (DrawButton("EXIT GAME", centerX, y, buttonWidth, buttonHeight))
		{
			m_ExitRequested = true;
			return;
		}

		if (canStart && !canEndless)
		{
			DrawCenteredText("ENDLESS needs a Dead Zone: GameObject > Dead Zone in the editor.", Linear(1.f, 0.5f, 0.4f, 1.f),
				centerX, y + buttonHeight + 24.f * m_UiScale, MediumFont(TextSize()));
		}
		if (!canStart)
		{
			const std::string problem = manager.GetSetupProblem();
			DrawCenteredText(problem.empty() ? std::string("The Game Manager could not start.") : problem, Linear(1.f, 0.5f, 0.4f, 1.f),
				centerX, y + buttonHeight + 24.f * m_UiScale, MediumFont(TextSize()));
		}
	}

	void GameHud::StartOrChoosePosition(GameManagerComponent& manager, bool freePlay)
	{
		if (manager.UseFormation)
		{
			m_PositionForFreePlay = freePlay;
			SetScreen(Screen::ChoosePosition, manager);
			return;
		}
		if (freePlay)
		{
			manager.StartFreePlay();
		}
		else
		{
			manager.StartFromMenu();
		}
		SetScreen(Screen::Playing, manager);
	}

	void GameHud::DrawChoosePosition(GameManagerComponent& manager)
	{
		const float centerX = m_Width * 0.5f;
		DrawRect(Linear(0.f, 0.02f, 0.f, 0.72f), 0.f, 0.f, m_Width, m_Height);

		float y = 36.f * m_UiScale;
		y += DrawCenteredText("Choose your position", kWhite, centerX, y, LargeFont(TextSize(1.6f))) + 6.f * m_UiScale;
		y += DrawCenteredText(m_PositionForFreePlay ? "FREE PLAY" : "START GAME", kDimTextColor, centerX, y, MediumFont(TextSize())) + 18.f * m_UiScale;

		const float buttonHeight = 50.f * m_UiScale * kTextScale;
		const float buttonY = m_Height - buttonHeight - 24.f * m_UiScale;
		const float nameSize = MediumFont(TextSize(1.2f));
		const float nameY = buttonY - nameSize - 20.f * m_UiScale;

		// The pitch from above, attacking upwards.
		const float pitchHeight = std::max(nameY - 16.f * m_UiScale - y, 100.f);
		const float pitchWidth = pitchHeight * 0.72f;
		const float left = centerX - pitchWidth * 0.5f;
		const float bottom = y + pitchHeight;
		const float middle = y + pitchHeight * 0.5f;
		const float thick = std::max(1.f, 2.f * m_UiScale);
		const ImU32 lineColor = Linear(1.f, 1.f, 1.f, 0.35f);
		const ImVec2 origin(m_Left, m_Top);
		DrawRect(Linear(0.02f, 0.12f, 0.03f, 0.9f), left, y, pitchWidth, pitchHeight);
		DrawOutline(left, y, pitchWidth, pitchHeight, thick, lineColor);
		DrawRect(lineColor, left, middle - thick * 0.5f, pitchWidth, thick);
		m_Draw->AddCircle(ImVec2(origin.x + centerX, origin.y + middle), pitchHeight * 0.087f, lineColor, 48, thick);
		const float boxWidth = pitchWidth * 0.59f;
		const float boxHeight = pitchHeight * 0.157f;
		DrawOutline(centerX - boxWidth * 0.5f, y, boxWidth, boxHeight, thick, lineColor);
		DrawOutline(centerX - boxWidth * 0.5f, bottom - boxHeight, boxWidth, boxHeight, thick, lineColor);

		const float radius = std::min(30.f * m_UiScale * kTextScale, pitchWidth * 0.075f);
		const float labelSize = std::min(MediumFont(TextSize(0.95f)), radius * 0.85f);
		auto drawPlace = [&](const char* label, float x, float placeY, ImU32 fill, ImU32 edge, ImU32 text)
		{
			const ImVec2 at(origin.x + x, origin.y + placeY);
			m_Draw->AddCircleFilled(at, radius, fill, 32);
			m_Draw->AddCircle(at, radius, edge, 32, thick);
			DrawLabel(label, text, x - MeasureWidth(label, labelSize) * 0.5f, placeY - labelSize * 0.5f, labelSize);
		};
		// The goalkeeper is there, but cannot be picked.
		drawPlace("GK", centerX, bottom - radius * 1.4f, Linear(0.f, 0.f, 0.f, 0.4f), Linear(1.f, 1.f, 1.f, 0.25f), Linear(1.f, 1.f, 1.f, 0.35f));

		int hovered = -1;
		int clicked = -1;
		for (int i = 0; i < football::kFormationPlaces; ++i)
		{
			const football::FormationPlace& place = football::GetFormationPlace(i);
			// The team stands closer together than the pitch is long: spread over it here.
			const float x = centerX + place.At.y / 2300.f * pitchWidth * 0.38f;
			const float placeY = middle - place.At.x / 2250.f * pitchHeight * 0.28f;
			const bool over = m_MouseValid && std::hypot(m_MouseX - x, m_MouseY - placeY) <= radius;
			const bool current = i == manager.PlayerPlace;
			hovered = over ? i : hovered;
			clicked = over && m_MouseClicked ? i : clicked;
			drawPlace(place.Short, x, placeY, over ? Linear(0.15f, 0.55f, 0.25f, 0.95f) : Linear(0.02f, 0.06f, 0.03f, 0.9f),
				over || current ? kWhite : Linear(1.f, 1.f, 1.f, 0.45f), over || current ? kWhite : Linear(1.f, 1.f, 1.f, 0.75f));
		}
		const int shown = hovered >= 0 ? hovered : manager.PlayerPlace;
		DrawCenteredText(football::GetFormationPlace(shown).Name, hovered >= 0 ? kWhite : kDimTextColor, centerX, nameY, nameSize);

		if (DrawButton("BACK", centerX, buttonY, 220.f * m_UiScale * kTextScale, buttonHeight))
		{
			SetScreen(Screen::MainMenu, manager);
			return;
		}
		if (clicked >= 0)
		{
			SoundEvents::Post(SoundEvent::UiClick, { 0.f, 0.f, 0.f }, 1.f);
			manager.PlayerPlace = clicked;
			if (m_PositionForFreePlay)
			{
				manager.StartFreePlay();
			}
			else
			{
				manager.StartFromMenu();
			}
			SetScreen(Screen::Playing, manager);
		}
	}

	void GameHud::DrawConfirmExit(GameManagerComponent& manager)
	{
		const float centerX = m_Width * 0.5f;
		DrawRect(Linear(0.f, 0.f, 0.f, 0.6f), 0.f, 0.f, m_Width, m_Height);

		const float panelWidth = 560.f * m_UiScale * kTextScale;
		const float panelHeight = 250.f * m_UiScale * kTextScale;
		const float panelX = centerX - panelWidth * 0.5f;
		const float panelY = m_Height * 0.5f - panelHeight * 0.5f;
		DrawRect(Linear(0.02f, 0.05f, 0.03f, 0.95f), panelX, panelY, panelWidth, panelHeight);
		DrawOutline(panelX, panelY, panelWidth, panelHeight, std::max(1.f, 2.f * m_UiScale), Linear(1.f, 1.f, 1.f, 0.5f));

		float y = panelY + 30.f * m_UiScale;
		y += DrawCenteredText("Back to the main menu?", kWhite, centerX, y, LargeFont(TextSize(1.5f)));
		y += 10.f * m_UiScale;
		DrawCenteredText("This run will end.", kDimTextColor, centerX, y, MediumFont(TextSize()));

		const float buttonWidth = 230.f * m_UiScale * kTextScale;
		const float buttonHeight = 52.f * m_UiScale * kTextScale;
		const float buttonY = panelY + panelHeight - buttonHeight - 30.f * m_UiScale;
		const float offset = buttonWidth * 0.5f + 16.f * m_UiScale;

		if (DrawButton("MAIN MENU", centerX - offset, buttonY, buttonWidth, buttonHeight))
		{
			manager.ReturnToMenu();
			SetScreen(Screen::MainMenu, manager);
			return;
		}
		if (DrawButton("KEEP PLAYING", centerX + offset, buttonY, buttonWidth, buttonHeight))
		{
			SetScreen(Screen::Playing, manager);
		}
	}

	void GameHud::DrawChooseUpgrade(GameManagerComponent& manager, bool keysAllowed)
	{
		using namespace football;
		RunUpgrades& run = manager.GetRunUpgrades();
		const UpgradeSettings& settings = manager.Upgrades;
		const std::vector<Upgrade> cards = run.GetCards();	// a copy: taking one clears them
		if (cards.empty())
		{
			SetScreen(Screen::Playing, manager);
			return;
		}
		const double open = ImGui::GetTime() - m_ScreenOpened;
		const bool ready = open > kCardDelay;
		const float centerX = m_Width * 0.5f;
		DrawRect(Linear(0.f, 0.02f, 0.f, 0.72f * std::clamp((float)open / 0.2f, 0.f, 1.f)), 0.f, 0.f, m_Width, m_Height);

		// The cards side by side in the middle, smaller if the window is narrow.
		const float count = (float)cards.size();
		const float scale = m_UiScale * std::min(1.f, m_Width * 0.94f / ((count * 360.f + (count - 1.f) * 36.f) * m_UiScale));
		const float cardWidth = 360.f * scale;
		const float cardHeight = 420.f * scale;
		const float cardGap = 36.f * scale;
		const float cardTop = m_Height * 0.5f - cardHeight * 0.45f;
		const float edge = 26.f * scale;

		const float titleSize = LargeFont(TextSize(1.6f));
		const float noteSize = MediumFont(TextSize());
		const float noteY = cardTop - 34.f * m_UiScale - noteSize;
		DrawCenteredText("For the rest of this run.", kDimTextColor, centerX, noteY, noteSize);
		DrawCenteredText("Choose an upgrade", kWhite, centerX, noteY - 10.f * m_UiScale - titleSize, titleSize);

		int picked = -1;
		for (int i = 0; i < (int)cards.size(); ++i)
		{
			const Upgrade upgrade = cards[(size_t)i];
			const UpgradeInfo& info = GetUpgradeInfo(upgrade);
			const UpgradeSettings::Item& item = settings.Get(upgrade);
			const CardLook& look = GetCardLook(info.Group);
			const ImU32 color = Linear(look.Color[0], look.Color[1], look.Color[2], 1.f);
			const int level = run.GetLevel(upgrade);
			const float x = centerX - 0.5f * (count * cardWidth + (count - 1.f) * cardGap) + (float)i * (cardWidth + cardGap);
			const bool hovered = ready && m_MouseValid && m_MouseX >= x && m_MouseX <= x + cardWidth && m_MouseY >= cardTop && m_MouseY <= cardTop + cardHeight;

			DrawRect(hovered ? Linear(0.05f, 0.12f, 0.07f, 0.98f) : Linear(0.015f, 0.04f, 0.022f, 0.96f), x, cardTop, cardWidth, cardHeight);
			DrawRect(color, x, cardTop, cardWidth, 8.f * scale);
			DrawOutline(x, cardTop, cardWidth, cardHeight, std::max(1.f, 2.f * m_UiScale), hovered ? kWhite : Linear(1.f, 1.f, 1.f, 0.3f));

			// Its key, and what it is about.
			const float key = 38.f * scale;
			const float keyY = cardTop + 32.f * scale;
			const float keySize = 24.f * scale;
			const std::string number = std::to_string(i + 1);
			DrawOutline(x + edge, keyY, key, key, std::max(1.f, 2.f * scale), Linear(1.f, 1.f, 1.f, hovered ? 0.9f : 0.5f));
			DrawLabel(number, kWhite, x + edge + (key - MeasureWidth(number, keySize)) * 0.5f, keyY + (key - keySize) * 0.5f, keySize);
			DrawLabel(look.Name, color, x + edge + key + 14.f * scale, keyY + (key - keySize) * 0.5f, keySize);

			// What it gives.
			DrawLabel(info.Name, kWhite, x + edge, cardTop + 98.f * scale, 33.f * scale);
			DrawLabel(DescribeAmount(upgrade, item.Step), color, x + edge, cardTop + 144.f * scale, 64.f * scale);
			DrawWrappedText(info.Text, kTextColor, x + edge, cardTop + 226.f * scale, cardWidth - 2.f * edge, 23.f * scale);

			// How often he has it already, and what it adds up to.
			const float pip = 16.f * scale;
			const float pipY = cardTop + cardHeight - 82.f * scale;
			if (item.Most <= 12)
			{
				for (int step = 0; step < item.Most; ++step)
				{
					const float pipX = x + edge + (float)step * (pip + 7.f * scale);
					if (step < level)
					{
						DrawRect(color, pipX, pipY, pip, pip);
					}
					else
					{
						DrawOutline(pipX, pipY, pip, pip, std::max(1.f, 2.f * scale), step == level ? color : Linear(1.f, 1.f, 1.f, 0.25f));
					}
				}
			}
			const std::string sum = level > 0
				? "You have " + DescribeAmount(upgrade, run.GetAmount(upgrade, settings)) + ", then " + DescribeAmount(upgrade, run.GetAmount(upgrade, settings) + item.Step)
				: std::string("New");
			DrawLabel(sum, kDimTextColor, x + edge, pipY + pip + 14.f * scale, 20.f * scale);

			const bool keyed = ready && keysAllowed && i < 9
				&& (ImGui::IsKeyPressed((ImGuiKey)(ImGuiKey_1 + i), false) || ImGui::IsKeyPressed((ImGuiKey)(ImGuiKey_Keypad1 + i), false));
			if ((hovered && m_MouseClicked) || keyed)
			{
				picked = i;
			}
		}

		std::string keys = "Press 1";
		for (int i = 1; i < (int)cards.size(); ++i)
		{
			keys += (i + 1 < (int)cards.size() ? ", " : " or ") + std::to_string(i + 1);
		}
		DrawCenteredText(keys + ", or click a card.", kDimTextColor, centerX, cardTop + cardHeight + 30.f * m_UiScale, noteSize);

		if (picked >= 0)
		{
			SoundEvents::Post(SoundEvent::UiClick, { 0.f, 0.f, 0.f }, 1.f);
			run.Take(picked);
			SetScreen(Screen::Playing, manager);
		}
	}

	void GameHud::DrawKeyboardDiagram(float left, float top, float keySize, float& outWidth, float& outHeight)
	{
		const float gap = keySize * 0.14f;
		const float edge = std::max(1.f, m_UiScale);
		const DiagramRow rows[] = {
			{ kKeyRow0, (int)std::size(kKeyRow0) },
			{ kKeyRow1, (int)std::size(kKeyRow1) },
			{ kKeyRow2, (int)std::size(kKeyRow2) },
			{ kKeyRow3, (int)std::size(kKeyRow3) },
			{ kKeyRow4, (int)std::size(kKeyRow4) },
		};
		const float keyTextSize = SmallFont(TextSize(0.9f));

		outWidth = 0.f;
		float y = top;
		for (const DiagramRow& row : rows)
		{
			float x = left;
			for (int i = 0; i < row.Count; ++i)
			{
				const DiagramKey& key = row.Keys[i];
				const float width = keySize * key.Width + gap * (key.Width - 1.f);
				const bool used = key.Use != KeyUse::None;

				DrawRect(GetKeyUseColor(key.Use), x, y, width, keySize);
				DrawOutline(x, y, width, keySize, edge, Linear(1.f, 1.f, 1.f, used ? 0.9f : 0.3f));

				const float textWidth = MeasureWidth(key.Label, keyTextSize);
				DrawLabel(key.Label, used ? IM_COL32(0, 0, 0, 255) : Linear(1.f, 1.f, 1.f, 0.45f),
					x + (width - textWidth) * 0.5f, y + (keySize - keyTextSize) * 0.5f, keyTextSize);
				x += width + gap;
			}
			outWidth = std::max(outWidth, x - gap - left);
			y += keySize + gap;
		}
		outHeight = y - gap - top;
	}

	void GameHud::DrawMouseDiagram(float left, float top, float width, float height)
	{
		const float edge = std::max(1.f, 2.f * m_UiScale);
		const float buttonHeight = height * 0.4f;
		const float halfWidth = width * 0.5f;
		const ImU32 outline = Linear(1.f, 1.f, 1.f, 0.8f);

		// Body, then the two buttons on top of it. The left one is the kick, the right one the fake.
		DrawRect(Linear(1.f, 1.f, 1.f, 0.07f), left, top, width, height);
		DrawRect(kKickColor, left, top, halfWidth, buttonHeight);
		DrawRect(kFakeColor, left + halfWidth, top, halfWidth, buttonHeight);
		DrawOutline(left, top, width, height, edge, outline);
		DrawOutline(left, top, halfWidth, buttonHeight, edge, outline);
		DrawOutline(left + halfWidth, top, halfWidth, buttonHeight, edge, outline);
		DrawCenteredText("MOUSE", kDimTextColor, left + halfWidth, top + height * 0.6f, SmallFont(TextSize()));
	}

	void GameHud::DrawHowToPlay(GameManagerComponent& manager)
	{
		const float centerX = m_Width * 0.5f;
		DrawRect(Linear(0.f, 0.02f, 0.f, 0.85f), 0.f, 0.f, m_Width, m_Height);
		float y = m_Height * 0.04f;
		y += DrawCenteredText("HOW TO PLAY", kWhite, centerX, y, LargeFont(TextSize(1.8f)));
		y += 24.f * m_UiScale;

		// Keyboard on the left, mouse on the right, laid out as one block and centred.
		const float keySize = 50.f * m_UiScale;
		const float keyboardWidthGuess = keySize * 9.4f;
		const float mouseWidth = 120.f * m_UiScale;
		const float mouseHeight = 190.f * m_UiScale;
		const float blockGap = 70.f * m_UiScale;
		const float blockLeft = centerX - (keyboardWidthGuess + blockGap + mouseWidth) * 0.5f;
		const float blockTop = y;

		float keyboardWidth = 0.f;
		float keyboardHeight = 0.f;
		DrawKeyboardDiagram(blockLeft, blockTop, keySize, keyboardWidth, keyboardHeight);
		DrawMouseDiagram(blockLeft + keyboardWidth + blockGap, blockTop + (keyboardHeight - mouseHeight) * 0.5f, mouseWidth, mouseHeight);

		// What each colour means.
		struct LegendLine
		{
			ImU32 Color;
			const char* Keys;
			const char* Text;
		};
		const LegendLine legend[] = {
			{ GetKeyUseColor(KeyUse::Move), "W A S D", "Move. The ball stays at your feet while you have it." },
			{ GetKeyUseColor(KeyUse::Scan), "Q / E", "Hold to glance left or right. A pass goes where you are looking." },
			{ GetKeyUseColor(KeyUse::Dash), "Space", "Dash with the ball: a burst of speed, the ball stays at your feet." },
			{ kKickColor, "Left mouse", "Hold to build power (half a second doubles it), release to pass." },
			{ kFakeColor, "Right mouse", "While holding the left: cancel with a fake pass. Opponents who see it may go for it." },
			{ Linear(1.f, 1.f, 1.f, 0.6f), "Mouse", "Aim. Look level for a ground pass, look up to lift it. The ring is where it stops." },
			{ GetKeyUseColor(KeyUse::Upgrade), "1 / 2 / 3", "Pick an upgrade: every few passes from level 5 on, one of three (or click it)." },
			{ GetKeyUseColor(KeyUse::Restart), "R", "Try again when you are out of lives." },
			{ GetKeyUseColor(KeyUse::Menu), "Esc", "Back to the main menu." },
		};

		const float legendSize = MediumFont(TextSize(0.95f));
		const float noteSize = MediumFont(TextSize(0.85f));
		const float lineHeight = legendSize + 8.f * m_UiScale;
		const float swatch = lineHeight * 0.45f;
		const float keysColumn = swatch + 14.f * m_UiScale;

		// The keys column is as wide as its widest entry, and the whole legend is centred.
		float keysWidth = 0.f;
		float textWidth = 0.f;
		for (const LegendLine& line : legend)
		{
			keysWidth = std::max(keysWidth, MeasureWidth(line.Keys, legendSize));
			textWidth = std::max(textWidth, MeasureWidth(line.Text, legendSize));
		}
		const float textColumn = keysColumn + keysWidth + 24.f * m_UiScale;
		const float legendLeft = std::max(centerX - (textColumn + textWidth) * 0.5f, kMargin * m_UiScale);

		y = blockTop + keyboardHeight + 30.f * m_UiScale;
		for (const LegendLine& line : legend)
		{
			DrawRect(line.Color, legendLeft, y + (lineHeight - swatch) * 0.4f, swatch, swatch);
			DrawLabel(line.Keys, kWhite, legendLeft + keysColumn, y, legendSize);
			DrawLabel(line.Text, kTextColor, legendLeft + textColumn, y, legendSize);
			y += lineHeight;
		}

		y += 12.f * m_UiScale;
		y += DrawCenteredText("Pass to a team-mate (blue marker). Opponents (red) cut out passes that come near them.", kDimTextColor, centerX, y, noteSize) + 6.f * m_UiScale;
		y += DrawCenteredText("An interception, a pass nobody reaches, or too long on the ball costs one of three lives.", kDimTextColor, centerX, y, noteSize) + 6.f * m_UiScale;
		y += DrawCenteredText("ENDLESS: the dead zone (red wall) follows you. Keep moving forward: touch it and the run is over.", kDimTextColor, centerX, y, noteSize);

		const float buttonHeight = 50.f * m_UiScale * kTextScale;
		const float buttonY = std::min(std::max(y + 24.f * m_UiScale, m_Height * 0.86f), m_Height - buttonHeight - 12.f * m_UiScale);
		if (DrawButton("BACK", centerX, buttonY, 220.f * m_UiScale * kTextScale, buttonHeight))
		{
			SetScreen(Screen::MainMenu, manager);
		}
	}

	// ---------------------------------------------------------------------------------------------
	// Gameplay HUD
	// ---------------------------------------------------------------------------------------------

	void GameHud::DrawGameplay(const PlayerComponent* player, const DrillHudState& state)
	{
		const bool gameOver = state.Active && state.GameOver;
		if (!gameOver)
		{
			DrawCrosshair();
			if (player != nullptr)
			{
				DrawAimMarker(*player);
				DrawPowerBar(*player);
			}
		}

		if (state.Active)
		{
			DrawScore(state);
			DrawLives(state);
			if (!gameOver)
			{
				DrawClock(state);
				if (state.EndlessRun)
				{
					DrawZoneGap(state);
				}
			}
			DrawResultMessage(state);
			if (gameOver)
			{
				DrawGameOver(state);
			}
		}
	}

	void GameHud::DrawCrosshair()
	{
		// Plain cross with a gap in the middle: it shows where the camera points without hiding the ball.
		const float centerX = m_Width * 0.5f;
		const float centerY = m_Height * 0.5f;
		const float gap = kCrosshairGap * m_UiScale;
		const float arm = kCrosshairArm * m_UiScale;
		const float thickness = std::max(1.f, kCrosshairThickness * m_UiScale);
		const float half = thickness * 0.5f;

		DrawRect(kCrosshairColor, centerX - gap - arm, centerY - half, arm, thickness);
		DrawRect(kCrosshairColor, centerX + gap, centerY - half, arm, thickness);
		DrawRect(kCrosshairColor, centerX - half, centerY - gap - arm, thickness, arm);
		DrawRect(kCrosshairColor, centerX - half, centerY + gap, thickness, arm);
		DrawRect(kCrosshairColor, centerX - half, centerY - half, thickness, thickness);
	}

	void GameHud::DrawAimMarker(const PlayerComponent& player)
	{
		// No ball in range, no marker: a marker with no ball would be a lie.
		std::vector<XMFLOAT3> path;
		XMFLOAT3 target = {};
		if (!player.PredictKick(player.GetPowerScale(), path, target) || path.size() < 2)
		{
			return;
		}

		const float thickness = std::max(1.f, 2.f * m_UiScale);
		const ImU32 markerColor = Linear(kAimMarkerColor[0], kAimMarkerColor[1], kAimMarkerColor[2], kAimMarkerColor[3]);

		// Dots along the predicted path, fading out towards the end.
		const float dotSize = std::max(2.f, 3.f * m_UiScale);
		for (size_t i = 1; i < path.size(); ++i)
		{
			float x = 0.f;
			float y = 0.f;
			if (!Project(path[i], x, y))
			{
				continue;
			}
			const float fade = 1.f - 0.6f * ((float)i / (float)path.size());
			DrawRect(Linear(kAimMarkerColor[0], kAimMarkerColor[1], kAimMarkerColor[2], kAimMarkerColor[3] * 0.55f * fade),
				x - dotSize * 0.5f, y - dotSize * 0.5f, dotSize, dotSize);
		}

		// A ring on the ground where the ball should stop. Built in the world and projected, so it lies
		// flat on the pitch and shrinks with distance like anything else.
		float previousX = 0.f;
		float previousY = 0.f;
		bool hasPrevious = false;
		bool ringComplete = true;
		for (int segment = 0; segment <= kAimRingSegments; ++segment)
		{
			const float angle = XM_2PI * (float)segment / (float)kAimRingSegments;
			const XMFLOAT3 world = { target.x + std::cos(angle) * kAimMarkerRadius, target.y + std::sin(angle) * kAimMarkerRadius, target.z };
			float x = 0.f;
			float y = 0.f;
			if (!Project(world, x, y))
			{
				hasPrevious = false;
				ringComplete = false;
				continue;
			}
			if (hasPrevious)
			{
				m_Draw->AddLine(ImVec2(m_Left + previousX, m_Top + previousY), ImVec2(m_Left + x, m_Top + y), markerColor, thickness);
			}
			previousX = x;
			previousY = y;
			hasPrevious = true;
		}

		// How far the pass would travel, next to the ring: useful for judging the power bar.
		float x = 0.f;
		float y = 0.f;
		if (ringComplete && Project(target, x, y))
		{
			const float meters = std::hypot(target.x - path[0].x, target.y - path[0].y) / 100.f;
			char label[32];
			std::snprintf(label, sizeof(label), "%.0f m", meters);
			DrawCenteredText(label, markerColor, x, y + 6.f * m_UiScale, SmallFont(TextSize()));
		}
	}

	void GameHud::DrawPowerBar(const PlayerComponent& player)
	{
		const float width = kPowerBarWidth * m_UiScale;
		const float height = kPowerBarHeight * m_UiScale;
		const float x = (m_Width - width) * 0.5f;
		const float y = m_Height - kPowerBarBottom * m_UiScale;

		const float fraction = player.GetChargeFraction();
		const bool charging = player.IsCharging();

		// Dim while idle so it does not shout, bright and warm as the power climbs.
		const ImU32 fillColor = charging
			? Linear(0.4f + 0.6f * fraction, 1.f - 0.55f * fraction, 0.25f, 0.95f)
			: Linear(1.f, 1.f, 1.f, 0.18f);
		DrawBar(x, y, width, height, charging ? fraction : 0.f, fillColor, kBarBackColor);

		char label[64];
		if (charging)
		{
			std::snprintf(label, sizeof(label), "POWER  x%.2f", player.GetPowerScale());
		}
		else
		{
			std::snprintf(label, sizeof(label), "Hold to charge");
		}
		const float size = SmallFont(TextSize());
		DrawCenteredText(label, charging ? kTextColor : kDimTextColor, m_Width * 0.5f, y - size - 4.f * m_UiScale, size);
	}

	void GameHud::DrawLives(const DrillHudState& state)
	{
		// Top right corner: the label, then one box per life, all right-aligned.
		const float size = kLifeSize * m_UiScale;
		const float gap = kLifeGap * m_UiScale;
		const float right = m_Width - kMargin * m_UiScale;
		const float top = kMargin * m_UiScale;

		const float labelHeight = DrawRightAlignedText("LIVES", kCornerTextColor, right, top, SmallFont(TextSize()));
		const float y = top + labelHeight + 6.f * m_UiScale;

		const int maxLives = std::max(state.MaxLives, 1);
		if (maxLives > 9)
		{
			// Too many for boxes (FREE PLAY): the number.
			DrawRightAlignedText(std::to_string(state.LivesLeft), kCornerTextColor, right, y, MediumFont(TextSize()));
			return;
		}
		const float left = right - (float)maxLives * size - (float)(maxLives - 1) * gap;
		for (int i = 0; i < maxLives; ++i)
		{
			const float boxX = left + (float)i * (size + gap);
			if (i < state.LivesLeft)
			{
				DrawRect(kLifeColor, boxX, y, size, size);
			}
			else
			{
				DrawOutline(boxX, y, size, size, std::max(1.f, 2.f * m_UiScale), kLostLifeColor);
			}
		}
	}

	void GameHud::DrawClock(const DrillHudState& state)
	{
		if (!state.OnTheClock)
		{
			return;
		}
		const float width = kClockBarWidth * m_UiScale;
		const float height = kClockBarHeight * m_UiScale;
		const float x = (m_Width - width) * 0.5f;
		const float y = m_Height * 0.5f + 46.f * m_UiScale;
		const float fraction = std::clamp(state.DecisionTimeLeft / state.DecisionTimeTotal, 0.f, 1.f);

		// Green with time to spare, red when it is nearly gone.
		const ImU32 fillColor = fraction > 0.35f ? Linear(0.35f, 0.95f, 0.45f, 0.9f) : Linear(1.f, 0.3f, 0.2f, 0.95f);
		DrawBar(x, y, width, height, fraction, fillColor, kBarBackColor);

		char label[32];
		std::snprintf(label, sizeof(label), "%.1f s", state.DecisionTimeLeft);
		DrawCenteredText(label, fillColor, m_Width * 0.5f, y + height + 4.f * m_UiScale, SmallFont(TextSize()));
	}

	void GameHud::DrawScore(const DrillHudState& state)
	{
		const float x = kMargin * m_UiScale;
		const float y = kMargin * m_UiScale;
		std::string line = "LEVEL " + std::to_string(state.Level + 1) + "   " + GetStageName(state.Level, state.EndlessLevel)
			+ "      PASSES " + std::to_string(state.PassesCompleted);
		if (state.FreePlay)
		{
			line = "FREE PLAY      " + line;
		}
		if (state.EndlessRun)
		{
			char distance[32];
			std::snprintf(distance, sizeof(distance), "ENDLESS   %.0f m      ", state.DistanceMeters);
			line = distance + line;
		}
		const float size = MediumFont(TextSize());
		DrawLabel(line, kCornerTextColor, x, y, size);
		const float hintSize = SmallFont(TextSize());
		DrawLabel("Hold left click to pass (right click: fake)   |   Q / E to scan", kCornerDimTextColor, x, y + size + 4.f * m_UiScale, hintSize);
		if (state.UpgradeIn > 0)
		{
			const std::string next = state.UpgradeIn == 1 ? "Next upgrade: 1 more pass" : "Next upgrade: " + std::to_string(state.UpgradeIn) + " more passes";
			DrawLabel(next, kCornerDimTextColor, x, y + size + hintSize + 8.f * m_UiScale, hintSize);
		}
	}

	void GameHud::DrawZoneGap(const DrillHudState& state)
	{
		// Top centre: how far behind the dead zone is. Under 6 m the screen edges go red, stronger the
		// closer it gets, and the number pulses: the warning works without looking back.
		const float gap = state.ZoneGapMeters;
		const float danger = std::clamp(1.f - gap / 6.f, 0.f, 1.f);
		if (danger > 0.f)
		{
			const float edge = 90.f * m_UiScale;
			const ImU32 red = Linear(0.8f, 0.02f, 0.01f, 0.45f * danger);
			const ImU32 clear = Linear(0.8f, 0.02f, 0.01f, 0.f);
			const ImVec2 topLeft(m_Left, m_Top);
			const ImVec2 bottomRight(m_Left + m_Width, m_Top + m_Height);
			m_Draw->AddRectFilledMultiColor(topLeft, ImVec2(bottomRight.x, m_Top + edge), red, red, clear, clear);
			m_Draw->AddRectFilledMultiColor(ImVec2(m_Left, bottomRight.y - edge), bottomRight, clear, clear, red, red);
			m_Draw->AddRectFilledMultiColor(topLeft, ImVec2(m_Left + edge, bottomRight.y), red, clear, clear, red);
			m_Draw->AddRectFilledMultiColor(ImVec2(bottomRight.x - edge, m_Top), bottomRight, clear, red, red, clear);
		}

		char label[48];
		std::snprintf(label, sizeof(label), "DEAD ZONE  %.1f m", gap);
		const float pulse = danger > 0.f ? 0.6f + 0.4f * std::fabs(std::sin((float)ImGui::GetTime() * (4.f + 8.f * danger))) : 1.f;
		const ImU32 color = gap < 6.f ? Linear(1.f, 0.25f, 0.2f, pulse) : kCornerTextColor;
		DrawCenteredText(label, color, m_Width * 0.5f, kMargin * m_UiScale, MediumFont(TextSize(1.1f)));
	}

	void GameHud::DrawResultMessage(const DrillHudState& state)
	{
		if (state.ResultMessageTimeLeft <= 0.f)
		{
			return;
		}
		const std::string message = GetDrillMessage(state.ResultMessage, state.ResultLivesLeft);
		if (message.empty())
		{
			return;
		}
		// Fades out over the last second.
		const float alpha = std::clamp(state.ResultMessageTimeLeft, 0.f, 1.f);
		DrawCenteredText(message, Linear(state.ResultColor.x, state.ResultColor.y, state.ResultColor.z, alpha),
			m_Width * 0.5f, m_Height * 0.26f, LargeFont(TextSize(1.3f)));
	}

	void GameHud::DrawGameOver(const DrillHudState& state)
	{
		// Dim the whole screen, then the result in the middle.
		DrawRect(kPanelColor, 0.f, 0.f, m_Width, m_Height);
		const float centerX = m_Width * 0.5f;
		float y = m_Height * 0.34f;

		y += DrawCenteredText(state.CaughtByZone ? "CAUGHT BY THE DEAD ZONE" : "OUT OF LIVES", Linear(1.f, 0.35f, 0.25f, 1.f), centerX, y, LargeFont(TextSize(2.f)));
		y += 14.f * m_UiScale;
		if (state.EndlessRun)
		{
			char distance[48];
			std::snprintf(distance, sizeof(distance), "%.0f m", state.DistanceMeters);
			y += DrawCenteredText(distance, kWhite, centerX, y, LargeFont(TextSize(1.8f)));
			y += 10.f * m_UiScale;
		}
		y += DrawCenteredText(std::to_string(state.PassesCompleted) + " passes completed", kWhite, centerX, y, LargeFont(TextSize(1.4f)));
		y += 10.f * m_UiScale;
		y += DrawCenteredText("reached level " + std::to_string(state.Level + 1) + ", " + GetStageName(state.Level, state.EndlessLevel),
			kDimTextColor, centerX, y, MediumFont(TextSize()));
		y += 24.f * m_UiScale;
		DrawCenteredText("R: try again      Esc: main menu", kTextColor, centerX, y, MediumFont(TextSize(1.1f)));
	}

	// ---------------------------------------------------------------------------------------------
	// Drawing helpers
	// ---------------------------------------------------------------------------------------------

	bool GameHud::DrawButton(const char* label, float centerX, float y, float width, float height, bool enabled, float labelSize)
	{
		const float x = centerX - width * 0.5f;
		const bool hovered = enabled && m_MouseValid && m_MouseX >= x && m_MouseX <= x + width && m_MouseY >= y && m_MouseY <= y + height;

		const ImU32 backColor = !enabled ? Linear(0.f, 0.f, 0.f, 0.3f)
			: hovered ? Linear(0.15f, 0.55f, 0.25f, 0.95f)
			: Linear(0.02f, 0.06f, 0.03f, 0.8f);
		const ImU32 edgeColor = hovered ? kWhite : Linear(1.f, 1.f, 1.f, 0.45f);
		const ImU32 labelColor = !enabled ? Linear(1.f, 1.f, 1.f, 0.35f) : hovered ? kWhite : Linear(1.f, 1.f, 1.f, 0.75f);

		DrawRect(backColor, x, y, width, height);
		DrawOutline(x, y, width, height, std::max(1.f, 2.f * m_UiScale), edgeColor);

		const float size = LargeFont(TextSize(labelSize));
		const float textWidth = MeasureWidth(label, size);
		DrawLabel(label, labelColor, centerX - textWidth * 0.5f, y + (height - size) * 0.5f, size);

		if (hovered && m_MouseClicked)
		{
			SoundEvents::Post(SoundEvent::UiClick, { 0.f, 0.f, 0.f }, 1.f);
			return true;
		}
		return false;
	}

	void GameHud::DrawRect(unsigned color, float x, float y, float width, float height)
	{
		m_Draw->AddRectFilled(ImVec2(m_Left + x, m_Top + y), ImVec2(m_Left + x + width, m_Top + y + height), color);
	}

	void GameHud::DrawOutline(float x, float y, float width, float height, float thickness, unsigned color)
	{
		DrawRect(color, x, y, width, thickness);
		DrawRect(color, x, y + height - thickness, width, thickness);
		DrawRect(color, x, y, thickness, height);
		DrawRect(color, x + width - thickness, y, thickness, height);
	}

	void GameHud::DrawBar(float x, float y, float width, float height, float fraction, unsigned fillColor, unsigned backColor)
	{
		DrawRect(backColor, x, y, width, height);
		const float fillWidth = width * std::clamp(fraction, 0.f, 1.f);
		if (fillWidth > 0.f)
		{
			DrawRect(fillColor, x, y, fillWidth, height);
		}
		DrawOutline(x, y, width, height, std::max(1.f, m_UiScale), Linear(1.f, 1.f, 1.f, 0.5f));
	}

	float GameHud::MeasureWidth(const std::string& text, float pixelSize) const
	{
		ImFont* font = m_Font != nullptr ? m_Font : ImGui::GetFont();
		return font->CalcTextSizeA(pixelSize, FLT_MAX, 0.f, text.c_str()).x;
	}

	void GameHud::DrawLabel(const std::string& text, unsigned color, float x, float y, float pixelSize)
	{
		ImFont* font = m_Font != nullptr ? m_Font : ImGui::GetFont();
		m_Draw->AddText(font, std::round(pixelSize), ImVec2(std::round(m_Left + x), std::round(m_Top + y)), color, text.c_str());
	}

	float GameHud::DrawCenteredText(const std::string& text, unsigned color, float centerX, float y, float pixelSize)
	{
		DrawLabel(text, color, centerX - MeasureWidth(text, pixelSize) * 0.5f, y, pixelSize);
		return pixelSize;
	}

	float GameHud::DrawRightAlignedText(const std::string& text, unsigned color, float rightX, float y, float pixelSize)
	{
		DrawLabel(text, color, rightX - MeasureWidth(text, pixelSize), y, pixelSize);
		return pixelSize;
	}

	void GameHud::DrawWrappedText(const std::string& text, unsigned color, float x, float y, float width, float pixelSize)
	{
		ImFont* font = m_Font != nullptr ? m_Font : ImGui::GetFont();
		m_Draw->AddText(font, std::round(pixelSize), ImVec2(std::round(m_Left + x), std::round(m_Top + y)), color, text.c_str(), nullptr, width);
	}

	bool GameHud::Project(const XMFLOAT3& world, float& outX, float& outY) const
	{
		const XMVECTOR clip = XMVector4Transform(XMVectorSet(world.x, world.y, world.z, 1.f), m_Camera->GetViewProjection());
		const float w = XMVectorGetW(clip);
		if (w <= 0.001f)
		{
			return false;
		}
		outX = (XMVectorGetX(clip) / w * 0.5f + 0.5f) * m_Width;
		outY = (0.5f - XMVectorGetY(clip) / w * 0.5f) * m_Height;
		return true;
	}
}
