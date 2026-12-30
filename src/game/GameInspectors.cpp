#include "game/GameInspectors.h"

#include "editor/ComponentInspector.h"
#include "game/AiManager.h"
#include "game/BallComponent.h"
#include "game/BotComponent.h"
#include "game/DeadZoneComponent.h"
#include "game/Formation.h"
#include "game/GameManager.h"
#include "game/LeagueData.h"
#include "game/PlayerComponent.h"
#include "game/PlayerModel.h"
#include "scene/Scene.h"

#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>

namespace ge
{
	namespace
	{
		using editor::ColorEditLinear;
		using editor::ObjectSlot;

		bool DrawBall(BallComponent& ball)
		{
			bool changed = false;
			changed |= ImGui::DragFloat("Radius (cm)", &ball.Radius, 0.05f, 5.f, 30.f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
			changed |= ImGui::DragFloat("Mass (kg)", &ball.Mass, 0.005f, 0.05f, 2.f, "%.3f", ImGuiSliderFlags_AlwaysClamp);
			changed |= ImGui::DragFloat3("Velocity (cm/s)", &ball.Velocity.x, 1.f);
			if (ImGui::TreeNode("Grass and bounce"))
			{
				changed |= ImGui::DragFloat("Rolling deceleration", &ball.RollingDeceleration, 1.f, 1.f, 1000.f, "%.0f cm/s2");
				ImGui::SetItemTooltip("The grass slows a rolling ball by this, plus the speed drag times its speed.");
				changed |= ImGui::DragFloat("Speed drag", &ball.SpeedDrag, 0.01f, 0.f, 3.f, "%.2f /s");
				changed |= ImGui::DragFloat("Grass factor", &ball.GrassFactor, 0.01f, 0.1f, 5.f, "%.2f");
				ImGui::SetItemTooltip("UE: blade height / 3.5 cm. Longer grass holds the ball back more.");
				changed |= ImGui::DragFloat("Stop speed", &ball.StopSpeed, 0.5f, 0.f, 200.f, "%.0f cm/s");
				changed |= ImGui::SliderFloat("Bounce restitution", &ball.BounceRestitution, 0.f, 1.f);
				changed |= ImGui::SliderFloat("Bounce grip", &ball.BounceGrip, 0.f, 1.f);
				ImGui::SetItemTooltip("How much of its pace the ball keeps on a bounce.");
				changed |= ImGui::DragFloat("Max hop speed", &ball.MaxHopSpeed, 1.f, 0.f, 1000.f, "%.0f cm/s");
				ImGui::SetItemTooltip("Rebounds slower than this are held on the grass: the ball rolls on.");
				ImGui::TreePop();
			}
			return changed;
		}

		bool DrawBot(BotComponent& bot)
		{
			bool changed = false;

			int side = (int)bot.Side;
			const char* sides[] = { "Home", "Away" };
			if (ImGui::Combo("Team", &side, sides, 2))
			{
				bot.Side = (TeamSide)side;
				changed = true;
			}

			int role = (int)bot.Role;
			const char* roles[] = { "Outfield", "Goalkeeper" };
			if (ImGui::Combo("Role", &role, roles, 2))
			{
				bot.Role = (BotRole)role;
				changed = true;
			}

			changed |= ImGui::DragInt("Shirt number", &bot.ShirtNumber, 0.1f, 1, 99, "%d", ImGuiSliderFlags_AlwaysClamp);
			changed |= ImGui::DragFloat("Run speed (cm/s)", &bot.RunSpeed, 5.f, 0.f, 1200.f, "%.0f", ImGuiSliderFlags_AlwaysClamp);
			changed |= ImGui::DragFloat("Kick strength", &bot.KickStrength, 0.01f, 0.f, 3.f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
			return changed;
		}

		bool DrawPlayer(PlayerComponent& player)
		{
			// Spawned by the Game Manager in play mode; tuning here lasts until Stop.
			bool changed = false;
			const DirectX::XMFLOAT3 velocity = player.GetVelocity();
			ImGui::Text("Speed %.0f cm/s   view yaw %.0f   pitch %.0f", std::hypot(velocity.x, velocity.y),
				DirectX::XMConvertToDegrees(player.GetYaw() + player.GetScanYaw()), DirectX::XMConvertToDegrees(player.GetPitch()));
			ImGui::SeparatorText("Movement");
			changed |= ImGui::DragFloat("Walk speed", &player.MaxWalkSpeed, 5.f, 50.f, 2000.f, "%.0f cm/s");
			changed |= ImGui::DragFloat("Acceleration", &player.MaxAcceleration, 10.f, 100.f, 10000.f, "%.0f cm/s2");
			ImGui::TextDisabled("The dash (Space): Game Manager > Dash (Space).");
			ImGui::SeparatorText("Look");
			changed |= ImGui::DragFloat("Eye height", &player.EyeHeight, 1.f, 50.f, 250.f, "%.0f cm");
			changed |= ImGui::DragFloat("Mouse sensitivity", &player.LookSensitivity, 0.0001f, 0.0002f, 0.02f, "%.4f");
			ImGui::SeparatorText("Kick");
			changed |= ImGui::DragFloat("Kick speed", &player.KickSpeed, 10.f, 100.f, 6000.f, "%.0f cm/s");
			changed |= ImGui::DragFloat("Charge time", &player.ChargeTime, 0.01f, 0.01f, 3.f, "%.2f s");
			changed |= ImGui::DragFloat("Max power", &player.MaxPowerScale, 0.01f, 1.f, 5.f, "x%.2f");
			changed |= ImGui::DragFloat("Kick range", &player.KickRange, 1.f, 20.f, 500.f, "%.0f cm");
			changed |= ImGui::DragFloat("Max kick angle", &player.MaxKickAngle, 0.5f, 0.f, 85.f, "%.0f deg");
			return changed;
		}

		bool DrawDeadZone(DeadZoneComponent& zone)
		{
			bool changed = false;
			changed |= ImGui::DragFloat("Speed (cm/s)", &zone.Speed, 1.f, 0.f, 1000.f, "%.0f");
			ImGui::SetItemTooltip("Constant for the whole run. The player walks at 600 cm/s; 150 is a slow walk.");
			changed |= ImGui::DragFloat("Start distance (cm)", &zone.StartDistance, 10.f, 100.f, 20000.f, "%.0f");
			ImGui::SetItemTooltip("How far behind the player the zone starts.");
			changed |= ImGui::DragFloat("Wall height (cm)", &zone.WallHeight, 1.f, 1.f, 1000.f, "%.0f");
			changed |= ImGui::DragFloat("Wall width (cm)", &zone.WallWidth, 100.f, 100.f, 100000.f, "%.0f");
			if (zone.IsRunning())
			{
				ImGui::TextDisabled("Running: the Game Manager moves it.");
			}
			else
			{
				ImGui::TextDisabled("Placed and moved by the Game Manager in ENDLESS.");
			}
			return changed;
		}

		/** The player's upgrades (Upgrades.h): when they come, then a row for each; what he has while playing. */
		bool DrawUpgrades(GameManagerComponent& manager, bool playing)
		{
			using namespace football;
			UpgradeSettings& settings = manager.Upgrades;
			bool changed = false;
			ImGui::TextDisabled("Every few passes the game waits and you pick a card, drawn at random:");
			ImGui::TextDisabled("a small step at something, for the rest of the run.");
			changed |= ImGui::Checkbox("On##upgrades", &settings.Enabled);
			ImGui::BeginDisabled(!settings.Enabled);
			changed |= ImGui::DragInt("Every (passes)", &settings.EveryPasses, 0.1f, 1, 9999);
			ImGui::SetItemTooltip("Passes completed. The screen counts them down, top left.");
			changed |= ImGui::SliderInt("Cards", &settings.Cards, 1, 5);
			ImGui::SetItemTooltip("How many there are to choose from; you pick one.");
			changed |= ImGui::Checkbox("START GAME", &settings.InStartGame);
			ImGui::SameLine();
			changed |= ImGui::Checkbox("FREE PLAY", &settings.InFreePlay);
			ImGui::SameLine();
			changed |= ImGui::Checkbox("ENDLESS", &settings.InEndless);
			ImGui::BeginDisabled(!settings.InStartGame && !settings.InFreePlay);
			changed |= ImGui::SliderInt("From level", &settings.FromLevel, 1, 5);
			ImGui::SetItemTooltip("START GAME and FREE PLAY: passes count from this level on. ENDLESS: from the start.");
			ImGui::EndDisabled();

			RunUpgrades& run = manager.GetRunUpgrades();
			const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp;
			if (ImGui::BeginTable("##upgrades", playing ? 4 : 3, flags))
			{
				ImGui::TableSetupColumn("Upgrade", ImGuiTableColumnFlags_None, 2.6f);
				ImGui::TableSetupColumn("One card", ImGuiTableColumnFlags_None, 1.1f);
				ImGui::TableSetupColumn("At most", ImGuiTableColumnFlags_None, 0.9f);
				if (playing)
				{
					ImGui::TableSetupColumn("You have", ImGuiTableColumnFlags_None, 1.2f);
				}
				ImGui::TableHeadersRow();
				for (int i = 0; i < kUpgradeCount; ++i)
				{
					const Upgrade upgrade = (Upgrade)i;
					const UpgradeInfo& info = GetUpgradeInfo(upgrade);
					UpgradeSettings::Item& item = settings.Items[(size_t)i];
					ImGui::PushID(i);
					ImGui::TableNextRow();
					ImGui::TableNextColumn();
					changed |= ImGui::Checkbox(info.Name, &item.On);
					ImGui::SetItemTooltip("%s\nOff: it is never drawn.", info.Text);
					ImGui::TableNextColumn();
					ImGui::SetNextItemWidth(-FLT_MIN);
					const char* format = info.Unit[0] == '%' ? "%.3g%%" : info.Unit[1] == 'd' ? "%.3g deg" : "%.3g s";
					changed |= ImGui::DragFloat("##step", &item.Step, info.HighestStep / 500.f, 0.f, info.HighestStep, format);
					ImGui::TableNextColumn();
					ImGui::SetNextItemWidth(-FLT_MIN);
					changed |= ImGui::DragInt("##most", &item.Most, 0.05f, 0, 99);
					if (playing)
					{
						ImGui::TableNextColumn();
						ImGui::SetNextItemWidth(-FLT_MIN);
						int level = run.GetLevel(upgrade);
						const std::string amount = level > 0 ? "%d: " + DescribeAmount(upgrade, run.GetAmount(upgrade, settings)) + (info.Unit[0] == '%' ? "%" : "") : std::string("-");
						if (ImGui::DragInt("##level", &level, 0.05f, 0, item.Most, amount.c_str(), ImGuiSliderFlags_AlwaysClamp))
						{
							run.SetLevel(upgrade, std::min(level, item.Most));	// this run's, not a setting
						}
					}
					ImGui::PopID();
				}
				ImGui::EndTable();
			}
			ImGui::EndDisabled();
			if (ImGui::Button("Defaults##upgrades"))
			{
				settings = UpgradeSettings();
				changed = true;
			}
			ImGui::SameLine();
			ImGui::BeginDisabled(!playing);
			if (ImGui::Button("Choose now"))
			{
				manager.OfferUpgrades();
			}
			ImGui::EndDisabled();
			ImGui::SetItemTooltip("While playing: lays the cards out now, however many passes there have been.\nYou have: drag it to try an upgrade at any strength in this run.");
			return changed;
		}

		bool DrawGameManager(GameManagerComponent& manager, const Scene& scene)
		{
			bool changed = false;

			ImGui::SeparatorText("Slots");
			changed |= ObjectSlot("Ball", manager.Ball, scene, [](const GameObject& o) { return o.GetComponent<BallComponent>() != nullptr; });
			changed |= ObjectSlot("Friendly bot template", manager.FriendlyBotTemplate, scene, [](const GameObject& o) { return o.GetComponent<BotComponent>() != nullptr; });
			changed |= ObjectSlot("Enemy bot template", manager.EnemyBotTemplate, scene, [](const GameObject& o) { return o.GetComponent<BotComponent>() != nullptr; });
			changed |= ObjectSlot("Dead zone", manager.DeadZone, scene, [](const GameObject& o) { return o.GetComponent<DeadZoneComponent>() != nullptr; });
			ImGui::SetItemTooltip("Only for ENDLESS. GameObject > Dead Zone creates one; its speed is set on it.");
			ImGui::TextDisabled("The player stands where the ball is placed.");

			ImGui::SeparatorText("Drill");
			changed |= ImGui::SliderInt("Passes per level", &manager.BallsPerLevel, 1, 30);
			changed |= ImGui::SliderInt("Levels", &manager.NumLevels, 1, 5);
			ImGui::SetItemTooltip("The last level never ends.");
			changed |= ImGui::SliderInt("Lives", &manager.NumLives, 1, 9);
			changed |= ImGui::SliderInt("Start at level", &manager.StartLevel, 1, manager.NumLevels);
			changed |= ImGui::SliderInt("Start at level(Endless)", &manager.EndlessStartLevel, 1, manager.NumLevels);
			ImGui::SetItemTooltip("For testing the later levels. 1 is the real start.");
			changed |= ImGui::SliderInt("FREE PLAY level", &manager.FreePlayLevel, 1, manager.NumLevels);
			ImGui::SetItemTooltip("FREE PLAY is START GAME's drill with its own level, lives and time.");
			changed |= ImGui::DragInt("FREE PLAY lives", &manager.FreePlayLives, 1.f, 1, 9999);
			changed |= ImGui::DragFloat("FREE PLAY time on the ball (s)", &manager.FreePlayTime, 1.f, 0.5f, 9999.f, "%.1f");
			ImGui::SetItemTooltip("For every pass. It does not get shorter as START GAME's does.");
			changed |= ImGui::Checkbox("Start in the main menu", &manager.StartInMenu);
			ImGui::SetItemTooltip("Off: Play goes straight into the drill.");
			changed |= ImGui::Checkbox("START GAME / ENDLESS start on the centre spot", &manager.StartOnCentreSpot);
			ImGui::SetItemTooltip("The player starts in the middle of the pitch, facing along it, wherever he was.\nOff: where he stands (ENDLESS runs the way he faces).");
			changed |= ImGui::Checkbox("START GAME: choose a position (4-3-3)", &manager.UseFormation);
			ImGui::SetItemTooltip("START GAME and FREE PLAY ask for your position first; your team-mates take the places\nround it, most of them in your own line. Off: the old layout round the centre spot.");
			ImGui::BeginDisabled(!manager.UseFormation);
			if (ImGui::BeginCombo("Position", football::GetFormationPlace(manager.PlayerPlace).Name))
			{
				for (int place = 0; place < football::kFormationPlaces; ++place)
				{
					if (ImGui::Selectable(football::GetFormationPlace(place).Name, place == manager.PlayerPlace))
					{
						manager.PlayerPlace = place;
						changed = true;
					}
				}
				ImGui::EndCombo();
			}
			ImGui::SetItemTooltip("The one marked in the menu, and the one used when Play does not start in the menu.");
			changed |= ImGui::DragFloat("Off their exact places by up to (cm)", &manager.FormationJitter, 5.f, 0.f, 800.f, "%.0f");
			changed |= ImGui::DragFloat("Furthest team-mate (cm)", &manager.FormationMaxDistance, 10.f, 1000.f, 8000.f, "%.0f");
			ImGui::SetItemTooltip("Places further from you than this are brought in to it.");
			ImGui::EndDisabled();
			changed |= ImGui::Checkbox("START GAME: back to the centre before new places", &manager.RecentreOnLayout);
			ImGui::SetItemTooltip("When a pass ends and the bots take new places, you, the ball and the bot who has it are\nmoved together so that you are on the centre spot. They look the same to you, and\nno bot is ever placed in the stands. Not in ENDLESS.");
			ImGui::BeginDisabled(!manager.RecentreOnLayout);
			changed |= ImGui::DragFloat("Only when further than (cm)", &manager.RecentreBeyond, 10.f, 0.f, 5000.f, "%.0f");
			ImGui::SetItemTooltip("From the centre spot. 0: every time. Higher: the pitch and the stands jump less often.");
			ImGui::EndDisabled();
			changed |= ImGui::Checkbox("Hide scene bots while playing", &manager.HideSceneBots);
			ImGui::SetItemTooltip("The bots placed in the editor (the templates too) disappear while playing;\nonly the spawned ones are on the pitch.");
			int seed = (int)manager.RandomSeed;
			if (ImGui::InputInt("Random seed (0: new every time)", &seed))
			{
				manager.RandomSeed = (unsigned)std::max(seed, 0);
				changed = true;
			}
			ImGui::SetItemTooltip("The layouts, the characters and the bots' choices. Another number: another game, the same every Play.");

			if (ImGui::TreeNode("Teams and layout"))
			{
				changed |= ImGui::SliderInt("Team-mates", &manager.NumTeammates, 1, 11);
				ImGui::SetItemTooltip("START GAME and FREE PLAY. ENDLESS has its own number (Endless, below). From the next Play.");
				changed |= ImGui::SliderInt("Opponents", &manager.NumOpponents, 0, 11);
				ImGui::SetItemTooltip("START GAME and FREE PLAY. One more joins on level 4. Never more than there are team-mates.");
				changed |= ImGui::DragFloatRange2("Distance from you (cm)", &manager.MinPassDistance, &manager.MaxPassDistance, 10.f, 200.f, 6000.f, "Min %.0f", "Max %.0f");
				ImGui::SetItemTooltip("Team-mates stand between these distances from you (their markers near them).");
				changed |= ImGui::DragFloat("Min spacing (cm)", &manager.MinBotSpacing, 10.f, 0.f, 3000.f, "%.0f");
				ImGui::SetItemTooltip("Team-mates at least this far from each other (best effort when there is no room).");
				changed |= ImGui::Checkbox("Six zones", &manager.ZoneLayout);
				ImGui::SetItemTooltip("Two team-mates in front (left and right), two level with you, two behind.\nOff: an even fan (Spread half angle).");
				if (manager.ZoneLayout)
				{
					changed |= ImGui::SliderFloat("Front zones", &manager.ZoneFrontAngle, 0.f, 180.f, "+-%.0f deg");
					changed |= ImGui::SliderFloat("Middle zones", &manager.ZoneMiddleAngle, 0.f, 180.f, "+-%.0f deg");
					changed |= ImGui::SliderFloat("Back zones", &manager.ZoneBackAngle, 0.f, 180.f, "+-%.0f deg");
					ImGui::SetItemTooltip("Degrees from straight ahead to each pair of zones (left and right).");
					changed |= ImGui::SliderFloat("Zone width", &manager.ZoneHalfWidth, 0.f, 60.f, "+-%.0f deg");
				}
				else
				{
					changed |= ImGui::SliderFloat("Spread half angle", &manager.SpreadHalfAngle, 10.f, 180.f, "%.0f deg");
					ImGui::SetItemTooltip("180: team-mates all the way round you, which is what scanning is for.");
				}
				changed |= ImGui::DragFloat("Tight mark (cm)", &manager.TightMarkDistance, 5.f, 50.f, 1000.f, "%.0f");
				changed |= ImGui::DragFloat("Loose mark (cm)", &manager.LooseMarkDistance, 5.f, 100.f, 2000.f, "%.0f");
				ImGui::TreePop();
			}
			if (ImGui::TreeNode("Bots"))
			{
				changed |= ImGui::DragFloat("Team-mate speed (cm/s)", &manager.FriendlySpeed, 5.f, 0.f, 1000.f, "%.0f");
				changed |= ImGui::DragFloat("Opponent speed (cm/s)", &manager.EnemySpeed, 5.f, 0.f, 1000.f, "%.0f");
				changed |= ImGui::SliderFloat("Speed gain per level", &manager.SpeedGainPerLevel, 0.f, 1.f);
				changed |= ImGui::SliderFloat("Max speed scale", &manager.MaxSpeedScale, 1.f, 4.f);
				changed |= ImGui::SliderFloat("Close-down speed scale", &manager.CloseDownSpeedScale, 1.f, 4.f);
				changed |= ImGui::DragFloat("Team-mate reach (cm)", &manager.FriendlyReach, 1.f, 20.f, 500.f, "%.0f");
				changed |= ImGui::DragFloat("... when standing (cm)", &manager.FriendlyReachStanding, 1.f, 20.f, 500.f, "%.0f");
				changed |= ImGui::DragFloat("Opponent reach (cm)", &manager.EnemyReach, 1.f, 20.f, 500.f, "%.0f");
				changed |= ImGui::DragFloat("Hold time (s)", &manager.HoldTime, 0.01f, 0.f, 5.f, "%.2f");
				changed |= ImGui::DragFloat3("Return pass x (lv 1-3)", manager.ReturnPassSpeedByLevel, 0.01f, 0.1f, 5.f, "%.2f");
				changed |= ImGui::DragFloat2("Return pass x (lv 4-5)", manager.ReturnPassSpeedByLevel + 3, 0.01f, 0.1f, 5.f, "%.2f");
				ImGui::TreePop();
			}
			ImGui::TextDisabled("How the bots think (levels, characters, tackles, sneaks): the AI Manager object.");
			if (manager.FindAiManager() == nullptr)
			{
				ImGui::TextColored(ImVec4(1.f, 0.75f, 0.3f, 1.f), "No AI Manager in the scene: the AI uses the defaults (GameObject > AI Manager).");
			}
			if (ImGui::TreeNode("Clock"))
			{
				changed |= ImGui::DragFloat("Start (s)", &manager.DecisionTimeStart, 0.05f, 0.3f, 10.f, "%.2f");
				changed |= ImGui::DragFloat("Mid (s)", &manager.DecisionTimeMid, 0.05f, 0.3f, 10.f, "%.2f");
				changed |= ImGui::DragFloat("Min (s)", &manager.DecisionTimeMin, 0.05f, 0.3f, 10.f, "%.2f");
				changed |= ImGui::DragInt("Shrinks from pass", &manager.ClockShrinkStartPass, 1.f, 0, 1000);
				changed |= ImGui::DragInt("Mid at pass", &manager.ClockMidPass, 1.f, 1, 1000);
				changed |= ImGui::DragInt("Min at pass", &manager.ClockMinPass, 1.f, 1, 1000);
				ImGui::TreePop();
			}
			if (ImGui::TreeNode("Endless"))
			{
				changed |= ImGui::SliderInt("Team-mates##endless", &manager.EndlessNumTeammates, 1, 11);
				ImGui::SetItemTooltip("In ENDLESS only. From the next Play.");
				changed |= ImGui::SliderInt("Opponents##endless", &manager.EndlessNumOpponents, 0, 11);
				ImGui::SetItemTooltip("In ENDLESS only (the chaser is one more). One more joins from level 4 (Start at level(Endless)).\nNever more than there are team-mates.");
				changed |= ImGui::Checkbox("Six zones in ENDLESS too", &manager.EndlessZoneLayout);
				ImGui::SetItemTooltip("Off: team-mates in a fan ahead along the run, so most passes go forward.\nOn: the six zones (Teams and layout) round the run direction; the back ones are kept off the zone.");
				ImGui::BeginDisabled(manager.EndlessZoneLayout);
				changed |= ImGui::SliderFloat("Team-mates within", &manager.EndlessSpreadHalfAngle, 10.f, 120.f, "+-%.0f deg");
				ImGui::SetItemTooltip("Team-mates stand within this angle of the run direction, so most passes go forward.");
				ImGui::EndDisabled();
				changed |= ImGui::DragFloat("Min. gap to the zone (cm)", &manager.EndlessMinZoneGap, 10.f, 100.f, 5000.f, "%.0f");
				changed |= ImGui::Checkbox("Stands go with the run", &manager.EndlessStands);
				ImGui::SetItemTooltip("The scene's stands repeat along the run, the run goes between them,\nand the grass is only grown between them.");
				changed |= ImGui::DragFloat("Stands ahead (cm)", &manager.StandsAhead, 100.f, 0.f, 300000.f, "%.0f");
				ImGui::SetItemTooltip("The copy that falls out of range behind reappears this far ahead.\nFar enough, and it appears where the stand is only a few pixels tall.");
				changed |= ImGui::DragFloat("Stands behind (cm)", &manager.StandsBehind, 100.f, 0.f, 100000.f, "%.0f");
				ImGui::TextDisabled("The sun ahead of the run: Grass and rendering, Sun and sky.");
				ImGui::TextDisabled("Zone speed and start distance: on the Dead Zone object.");
				ImGui::TreePop();
			}
			if (ImGui::TreeNode("Player model"))
			{
				ImGui::TextDisabled("A glTF model (.gltf, .glb) the bots wear instead of the code-built figure, bent by");
				ImGui::TextDisabled("the same poses. Put the files in assets/models. Colours come from the kit.");
				const std::vector<std::string> files = playermodel::ListModelFiles();
				auto pickFile = [&](const char* label, std::string& path, const char* none)
				{
					bool picked = false;
					if (ImGui::BeginCombo(label, path.empty() ? none : path.c_str()))
					{
						if (ImGui::Selectable(none, path.empty()))
						{
							path.clear();
							picked = true;
						}
						for (const std::string& file : files)
						{
							if (ImGui::Selectable(file.c_str(), file == path))
							{
								path = file;
								picked = true;
							}
						}
						ImGui::EndCombo();
					}
					return picked;
				};
				changed |= pickFile("Model", manager.PlayerModel, "(the code-built figure)");
				if (files.empty())
				{
					ImGui::TextDisabled("No model files in assets/models yet.");
				}
				ImGui::BeginDisabled(manager.PlayerModel.empty());
				changed |= pickFile("Hair", manager.HairModel, "(none)");
				ImGui::SetItemTooltip("A separate hair file made for the same model: it follows the head.");
				changed |= ImGui::ColorEdit3("Hair colour", &manager.HairColor.x);
				changed |= ImGui::DragFloat("Height (cm)", &manager.PlayerModelHeight, 0.5f, 0.f, 400.f, manager.PlayerModelHeight > 0.f ? "%.1f" : "as modelled");
				ImGui::SetItemTooltip("Feet to the top of the head. The figure takes the model's measurements either way.");
				static const float kTurns[] = { 0.f, 90.f, 180.f, -90.f };
				static const char* const kTurnNames[] = { "as glTF (facing +Z)", "90 degrees", "180 degrees", "-90 degrees" };
				int turn = 0;
				for (int i = 0; i < 4; ++i)
				{
					turn = std::fabs(manager.PlayerModelTurn - kTurns[i]) < 1.f ? i : turn;
				}
				if (ImGui::Combo("Turn", &turn, kTurnNames, 4))
				{
					manager.PlayerModelTurn = kTurns[turn];
					changed = true;
				}
				ImGui::SetItemTooltip("For a model that does not face glTF's front: if the bots run sideways or backwards.");
				ImGui::EndDisabled();
				ImGui::TextWrapped("%s", playermodel::GetStatus().c_str());
				const std::vector<std::string>& report = playermodel::GetReport();
				if (!report.empty() && ImGui::TreeNode("How it was fitted"))
				{
					for (const std::string& line : report)
					{
						ImGui::TextUnformatted(line.c_str());
					}
					ImGui::TreePop();
				}
				ImGui::TreePop();
			}
			if (ImGui::TreeNode("Dash (Space)"))
			{
				changed |= ImGui::DragFloat("Speed (cm/s)", &manager.DashSpeed, 5.f, 600.f, 6000.f, "%.0f");
				ImGui::SetItemTooltip("Your run with the ball at your feet when you press Space. You walk at 600.");
				changed |= ImGui::DragFloat("Time (s)", &manager.DashTime, 0.01f, 0.f, 60.f, manager.DashTime > 0.f ? "%.2f" : "no dash");
				ImGui::SetItemTooltip("How long you keep that speed; then you slow down to a walk. It ends when you pass. 0: no dash.");
				changed |= ImGui::DragFloat("Safe from tackles", &manager.DashInvulnerableTime, 0.01f, 0.f, 60.f, "%.2f s");
				ImGui::SetItemTooltip("From the start of a dash: a tackle that reaches you then misses. 0: off.");
				ImGui::TreePop();
			}
			if (ImGui::TreeNode("Upgrades"))
			{
				changed |= DrawUpgrades(manager, scene.IsPlaying());
				ImGui::TreePop();
			}
			if (ImGui::TreeNode("Player and scan"))
			{
				changed |= ImGui::SliderFloat("Scan angle", &manager.ScanAngle, 10.f, 120.f, "%.0f deg");
				changed |= ImGui::SliderFloat("Scan speed", &manager.ScanSpeed, 1.f, 30.f);
				changed |= ImGui::DragFloat("Eye height (cm)", &manager.EyeHeight, 1.f, 50.f, 250.f, "%.0f");
				changed |= ImGui::DragFloat("Ball distance (cm)", &manager.HoldDistance, 1.f, 20.f, 200.f, "%.0f");
				changed |= ImGui::Checkbox("Player body", &manager.PlayerBody);
				ImGui::SetItemTooltip("A body for the player, only to be seen: the team-mates' figure (or player model) in his own kit.\nIn first person without its head, so looking down shows the legs; with the free camera all of him.\nFrom the next Play.");
				ImGui::BeginDisabled(!manager.PlayerBody);
				changed |= ImGui::ColorEdit3("Player kit", &manager.PlayerKitColor.x);
				changed |= ImGui::DragFloat("Body behind the eyes (cm)", &manager.PlayerBodyBack, 0.5f, 0.f, 60.f, "%.0f");
				ImGui::SetItemTooltip("In first person: more shows more of the legs and feet when looking down.");
				ImGui::EndDisabled();
				ImGui::TreePop();
			}

			if (scene.IsPlaying())
			{
				ImGui::SeparatorText("Now");
				ImGui::Text("Level %d (%s)   passes %d   lives %d", manager.GetLevel() + 1, GameManagerComponent::GetLevelName(manager.GetLevel()),
					manager.GetPassesCompleted(), manager.GetLivesLeft());
			}
			else
			{
				const std::string problem = manager.GetSetupProblem();
				if (problem.empty())
				{
					ImGui::TextDisabled("Ready: press Play (Ctrl+P).");
				}
				else
				{
					ImGui::TextColored(ImVec4(1.f, 0.45f, 0.3f, 1.f), "%s", problem.c_str());
				}
			}
			return changed;
		}

		/** AI Manager > Premier League data. game: only while playing, to show who the bots are. */
		bool DrawLeagueData(AiManagerComponent& ai, const GameManagerComponent* game)
		{
			namespace league = football::league;
			static const char* const kLines[football::kLineCount] = { "defender", "midfielder", "forward" };
			constexpr float kToKmh = 0.036f;	// from cm/s
			football::LeagueSettings& settings = ai.League;
			bool changed = false;
			ImGui::TextDisabled("Numbers of real players, picked at random for every bot.");
			changed |= ImGui::SliderInt("From level", &settings.FromLevel, 1, 5, settings.FromLevel == 5 ? "only on level 5" : settings.FromLevel == 1 ? "on every level" : "%d");
			ImGui::SetItemTooltip("Below it all bots have the game's own numbers. ENDLESS is level 5, FREE PLAY the level it is set to.");
			changed |= ImGui::Checkbox("Top speed", &settings.TopSpeed);
			ImGui::SetItemTooltip("The fastest the players of one club ran in 38 matches (2019/20 and 2020/21): defenders 34.7 km/h, midfielders\n33.7, forwards 35.4, give or take 1.3. Every move of the bot is that much faster or slower than the others',\nand an opponent cutting out a pass sprints flat out. Without it: the Game Manager's speeds.");
			changed |= ImGui::Checkbox("Reaction time", &settings.ReactionTime);
			ImGui::SetItemTooltip("0.36 s, give or take 0.03: outfield players tested in a study of a Premier League club. In place of Levels >\nReaction time, or of a team-mate's 0.15 s. E1 and E3 still react in their share of it (Characters).\nThe presser keeps his own (Characters > Presser, x the level's): with a human reaction time half of the passes\ninto the run of the man he left get past him.");
			ImGui::BeginDisabled(!settings.TopSpeed || !settings.ReactionTime);
			changed |= ImGui::Checkbox("Only one of them per bot, at random", &settings.OnePerBot);
			ImGui::SetItemTooltip("Every bot gets a real top speed or a real reaction time, for the whole run, and keeps the game's own number\nfor the other one. Off: every bot gets both.");
			ImGui::EndDisabled();
			ImGui::BeginDisabled(!settings.TopSpeed && !settings.ReactionTime);
			changed |= ImGui::DragFloat("How much they differ", &settings.Spread, 0.01f, 0.f, 5.f, "x%.2f");
			ImGui::SetItemTooltip("x1: as much as the real ones. 0: all the same. Higher: the fast and the slow ones are easier to tell apart.\nNobody is faster than the record, 37.4 km/h.");

			const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp;
			if (ImGui::BeginTable("##league", 4, flags))
			{
				ImGui::TableSetupColumn("Real players");
				ImGui::TableSetupColumn("Slowest");
				ImGui::TableSetupColumn("Average");
				ImGui::TableSetupColumn("Quickest");
				ImGui::TableHeadersRow();
				for (int row = 0; row <= football::kLineCount; ++row)
				{
					const bool speed = row < football::kLineCount;
					ImGui::TableNextRow();
					ImGui::TableNextColumn();
					ImGui::TextUnformatted(speed ? kLines[row] : "reaction");
					for (const float rank : { 0.01f, 0.5f, 0.99f })
					{
						ImGui::TableNextColumn();
						if (speed)
						{
							ImGui::Text("%.1f km/h", league::GetTopSpeed((football::Line)row, rank, settings.Spread) * kToKmh);
						}
						else
						{
							ImGui::Text("%.2f s", league::GetReactionTime(rank, settings.Spread));
						}
					}
				}
				ImGui::EndTable();
			}
			ImGui::EndDisabled();
			if (game != nullptr && ImGui::TreeNode("Who is playing now"))
			{
				ImGui::TextDisabled("Grey: the game's own number.");
				if (ImGui::BeginTable("##players", 4, flags))
				{
					ImGui::TableSetupColumn("Bot");
					ImGui::TableSetupColumn("Plays as");
					ImGui::TableSetupColumn("Top speed");
					ImGui::TableSetupColumn("Reacts in");
					ImGui::TableHeadersRow();
					for (const bool opponents : { true, false })
					{
						for (const GameManagerComponent::PlayerNumbers& player : game->GetPlayerNumbers(opponents))
						{
							ImGui::TableNextRow();
							ImGui::TableNextColumn();
							ImGui::TextUnformatted(player.Name.c_str());
							ImGui::TableNextColumn();
							ImGui::TextUnformatted(kLines[(int)player.InLine]);
							ImGui::TableNextColumn();
							player.TopSpeed > 0.f ? ImGui::Text("%.1f km/h", player.TopSpeed * kToKmh) : ImGui::TextDisabled("-");
							ImGui::TableNextColumn();
							player.OwnReactionTime ? ImGui::Text("%.2f s", player.ReactionTime) : ImGui::TextDisabled("%.2f s", player.ReactionTime);
						}
					}
					ImGui::EndTable();
				}
				ImGui::TreePop();
			}
			return changed;
		}

		/** A chance (0..1), shown in percent. */
		bool ChanceSlider(const char* label, float& chance)
		{
			float percent = chance * 100.f;
			if (!ImGui::SliderFloat(label, &percent, 0.f, 100.f, "%.0f%%", ImGuiSliderFlags_AlwaysClamp))
			{
				return false;
			}
			chance = percent / 100.f;
			return true;
		}

		bool DrawAiManager(AiManagerComponent& ai, const Scene& scene)
		{
			bool changed = false;
			// The Game Manager runs the bots and referees; these are only their settings. Its counts and
			// "try it" buttons are here for convenience.
			GameManagerComponent* game = scene.FindComponent<GameManagerComponent>();
			const bool playing = scene.IsPlaying() && game != nullptr && game->IsReady();
			if (game != nullptr && game->FindAiManager() != &ai)
			{
				ImGui::TextColored(ImVec4(1.f, 0.75f, 0.3f, 1.f), "Not used: the Game Manager uses the first AI Manager in the scene.");
			}

			if (ImGui::TreeNode("Levels"))
			{
				ImGui::TextDisabled("How sharp the opponents are on each level (the AI debugger shows them think).");
				static const char* const kLevelNames[5] = { "1 Beginner", "2 Amateur", "3 Semi-Pro", "4 Professional", "5 Championship" };
				for (int level = 0; level < 5; ++level)
				{
					football::AiProfile& profile = ai.Levels[level];
					ImGui::PushID(level);
					if (ImGui::TreeNode(kLevelNames[level]))
					{
						changed |= ImGui::SliderFloat("Reaction time (s)", &profile.ReactionTime, 0.f, 1.f, "%.2f");
						ImGui::SetItemTooltip("They see the world as it was this long ago.\nA bot with a real player's (Premier League data) goes by that instead.");
						changed |= ImGui::SliderFloat("Vision (+- deg)", &profile.VisionHalfAngle, 10.f, 180.f, "%.0f");
						ImGui::SetItemTooltip("How wide their vision cone is: degrees either side of where the head points.");
						float visionMetres = profile.VisionRange / 100.f;
						if (ImGui::DragFloat("Vision range (m)", &visionMetres, 0.5f, 1.f, 500.f, "%.0f m"))
						{
							profile.VisionRange = visionMetres * 100.f;
							changed = true;
						}
						ImGui::SetItemTooltip("How far every bot sees inside its cone (team-mates too). The pitch is 111 m long.\nF3 draws the selected bot's cone this long.");
						changed |= ImGui::DragFloat("Head turn speed (deg/s)", &profile.HeadTurnRate, 5.f, 30.f, 2000.f, "%.0f");
						ImGui::SetItemTooltip("How fast an opponent turns his head: to glance at his man, to find the ball.\nSlower = a longer moment you can pass while he looks away.");
						changed |= ImGui::SliderFloat("Shoulder check every (s)", &profile.ShoulderCheckInterval, 0.3f, 10.f, "%.1f");
						ImGui::SetItemTooltip("How often a marker glances at the man behind him: the wait from the end of one glance to\nthe start of the next (x 0.7-1.3 at random). In between, he goes by his memory of him.");
						changed |= ImGui::DragFloatRange2("Glance lasts (s)", &profile.GlanceMin, &profile.GlanceMax, 0.01f, 0.05f, 5.f, "%.2f", "%.2f");
						ImGui::SetItemTooltip("How long he looks at his man each time, at random between the two (counted from the start\nof the glance, so the head turning there is part of it). With \"Predicts his man for\" on, he\nlooks up to 0.4 s longer if he has not yet seen which way his man is running.\nHow fast the head gets there: Head turn speed. How often: Shoulder check every.");
						changed |= ImGui::SliderFloat("Predicts his man for (s)", &profile.PredictManFor, 0.f, 2.f, profile.PredictManFor > 0.f ? "%.2f" : "off");
						ImGui::SetItemTooltip("A marker remembers where he saw his man (every 0.1 s while looking) and guesses where he\nhas gone from the way he was moving, up to this far ahead. Off: he marks where he last saw him,\nand stops there until his next glance. A sudden change of direction fools him either way.\nAI debugger: Perception (guess, memory) and F3 > Beliefs.");
						changed |= ImGui::DragFloat("Glances early when unsure (cm)", &profile.GlanceWhenUnsure, 5.f, 0.f, 3000.f, profile.GlanceWhenUnsure > 0.f ? "%.0f" : "only on the clock");
						ImGui::SetItemTooltip("He looks back before his next shoulder check once his man could be this far from where he\nlast saw him (his speed x the time since). A man standing still never makes him unsure.\nMore glances: he finds his man sooner, but he is looking away from the ball more often.\nOff by default: in the tests it made the marking worse, not better.");
						changed |= ImGui::SliderFloat("Catch-up sprint", &profile.CatchUpSprint, 0.f, 1.f, profile.CatchUpSprint > 0.f ? "+%.2f" : "off");
						ImGui::SetItemTooltip("A marker his man has run away from sprints to get back: from \"Catch-up from\" off his spot,\nup to (1 + this) x his speed at \"flat out at\". Off: he never runs faster than a man making a run.");
						changed |= ImGui::DragFloatRange2("Catch-up from / flat out at (cm)", &profile.CatchUpFrom, &profile.CatchUpFull, 5.f, 0.f, 5000.f, "%.0f", "%.0f");
						ImGui::SetItemTooltip("Distances from the spot he marks from (not from his man; a tight marker's spot is already\n2 m in front of his man). Closer than the first: his normal speed. The sprint grows to the\nfull catch-up sprint at the second.");
						changed |= ImGui::DragFloat("Slow down from (cm)", &profile.SlowFrom, 5.f, 0.f, 2000.f, profile.SlowFrom > 0.f ? "%.0f" : "as his speed needs");
						ImGui::SetItemTooltip("A marker starts slowing down at least this far from his spot, evenly to a stop on it:\nclose in, gather, settle. 0: only as early as his speed needs (Marking > Markers brake in time),\nquicker onto the spot.");
						changed |= ImGui::SliderFloat("Reads the eyes", &profile.ReadTheEyes, 0.f, 1.f, "%.2f");
						ImGui::SetItemTooltip("How far a marker steps into the lane when the passer looks at his man.");
						changed |= ImGui::DragFloat("Intercept range (cm)", &profile.InterceptRange, 5.f, 0.f, 3000.f, "%.0f");
						ImGui::SetItemTooltip("How far a marker leaves his man to cut out a pass he can reach before the ball.");
						changed |= ImGui::DragFloat("Reacts unseen within (cm)", &profile.ReactUnseenWithin, 5.f, 0.f, 2000.f, profile.ReactUnseenWithin > 0.f ? "%.0f" : "only by sight");
						ImGui::SetItemTooltip("An opponent this close to the path of your pass goes for it even if he did not see\nyou play it (he hears the kick), a reaction time after it. Further away he has to see it.\nNot the ENDLESS chaser, nor one in a tackle; nobody on Beginner.");
						changed |= ImGui::DragFloat("Team-mates look for space within (cm)", &profile.GetOpenRadius, 5.f, 0.f, 2000.f, "%.0f");
						changed |= ImGui::DragFloat("Sneaks up after (s)", &profile.SneakAfter, 0.05f, 0.f, 20.f, profile.SneakAfter > 0.f ? "%.2f" : "never");
						ImGui::SetItemTooltip("An opponent you have not looked at for this long creeps up to steal the ball\n(if he is close enough: Sneak and steal). 0: not on this level. E4s have their own time.");
						if (ImGui::Button("Defaults"))
						{
							profile = football::GetDefaultProfile(level);
							changed = true;
						}
						ImGui::TreePop();
					}
					ImGui::PopID();
				}
				ImGui::TreePop();
			}

			if (ImGui::TreeNode("Premier League data"))
			{
				changed |= DrawLeagueData(ai, playing ? game : nullptr);
				ImGui::TreePop();
			}

			if (ImGui::TreeNode("Characters"))
			{
				changed |= ImGui::Checkbox("Bot characters (random per run)", &ai.BotTypes);
				ImGui::SetItemTooltip("Off: everyone plays the plain way. The AI debugger shows who is what.");
				changed |= ImGui::Checkbox("Bots are solid (they go round each other)", &ai.SolidBots);
				ImGui::SetItemTooltip("A bot in the way has to be walked round, and bots that still meet are pushed apart.\nA team-mate shielding (F1, arms out) stands his ground: the opponent must go round him.\nOff: they walk through each other (as before).");
				ImGui::TextDisabled("Spawn: layouts roll among the characters ticked (none ticked: plain).");
				ImGui::TextDisabled("Speed: x the team's speed (which grows with the passes). Reaction: x the level's");
				ImGui::TextDisabled("reaction time for opponents, x 0.15 s for team-mates (or x a real player's);");
				ImGui::TextDisabled("never under \"at least\".");
				ImGui::BeginDisabled(!ai.BotTypes);
				const auto drawCharacter = [&](bool opponent, int type, football::CharacterSettings& c, const char* name)
				{
					ImGui::PushID(opponent ? 100 + type : type);
					const bool open = ImGui::TreeNode("##character", "%s%s", name, c.Spawn ? "" : "   (not spawned)");
					if (open)
					{
						ImGui::PushTextWrapPos(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX());
						ImGui::TextDisabled("%s", AiManagerComponent::GetDescription(opponent, type));
						ImGui::PopTextWrapPos();
						changed |= ImGui::Checkbox("Spawn", &c.Spawn);
						changed |= ImGui::SliderFloat("Speed", &c.SpeedScale, 0.1f, 3.f, "x%.2f");
						changed |= ImGui::SliderFloat("Reaction", &c.ReactionScale, 0.f, 3.f, "x%.2f");
						changed |= ImGui::SliderFloat("Reaction at least", &c.ReactionMin, 0.f, 1.5f, "%.2f s");
						if (!opponent && type == (int)football::FriendType::ArmsCrossed)
						{
							football::ArmsCrossedSettings& f4 = ai.ArmsCrossed;
							ImGui::SeparatorText("Wakes up");
							changed |= ImGui::Checkbox("Wakes up after a while", &f4.WakesUp);
							ImGui::SetItemTooltip("Hands up, he runs into the emptiest space: the direction furthest from the\nthree opponents nearest to him. Until the next layout. Not on levels where nobody moves.");
							ImGui::BeginDisabled(!f4.WakesUp);
							changed |= ImGui::DragFloatRange2("After (s, random)", &f4.WakeAfterMin, &f4.WakeAfterMax, 0.05f, 0.f, 60.f, "min %.2f", "max %.2f");
							ImGui::SetItemTooltip("From the layout (every reception lays everybody out again).");
							changed |= ImGui::SliderFloat("Run speed", &f4.RunSpeedScale, 0.1f, 3.f, "x%.2f");
							changed |= ImGui::DragFloat("Judges space (cm ahead)", &f4.LookAhead, 10.f, 50.f, 3000.f, "%.0f");
							changed |= ImGui::DragFloat("New direction every (s)", &f4.Repick, 0.01f, 0.1f, 10.f, "%.2f");
							ImGui::EndDisabled();
						}
						if (opponent && type == (int)football::EnemyType::LaneBlocker)
						{
							changed |= ImGui::DragFloat("Blocks from his man (cm)", &ai.LaneBlockerDistance, 5.f, 0.f, 3000.f, ai.LaneBlockerDistance > 0.f ? "%.0f" : "the layout's");
							ImGui::SetItemTooltip("How far in front of his man he stands on the lane (towards the passer). Small: right on\nhis man; large: out towards the middle. 0: the layout's (2 m, or 7.5 m when he is the\nlayout's one loose marker). Marking the team-mate with the ball, he stands aside as always.");
						}
						if (opponent && type == (int)football::EnemyType::Sneak)
						{
							ImGui::TextDisabled("How soon, how far, how fast he sneaks: Sneak and steal > E4.");
						}
						if (ImGui::SmallButton("Defaults"))
						{
							c = football::GetDefaultCharacter(opponent, type);
							if (!opponent && type == (int)football::FriendType::ArmsCrossed)
							{
								ai.ArmsCrossed = football::ArmsCrossedSettings();
							}
							changed = true;
						}
						ImGui::TreePop();
					}
					ImGui::PopID();
				};
				ImGui::SeparatorText("Team-mates");
				for (int type = 0; type < football::kFriendTypeCount; ++type)
				{
					drawCharacter(false, type, ai.Friends[type], football::ToString((football::FriendType)type));
				}
				ImGui::SeparatorText("Opponents");
				for (int type = 0; type < football::kRolledEnemyTypeCount; ++type)
				{
					drawCharacter(true, type, ai.Enemies[type], football::ToString((football::EnemyType)type));
				}
				ImGui::EndDisabled();

				ImGui::SeparatorText("ENDLESS");
				football::ChaserSettings& chaser = ai.Chaser;
				ImGui::PushID("chaser");
				if (ImGui::TreeNode("##chaser", "Chaser%s", chaser.Spawn ? "" : "   (not spawned)"))
				{
					ImGui::PushTextWrapPos(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX());
					ImGui::TextDisabled("%s", AiManagerComponent::GetDescription(true, (int)football::EnemyType::Chaser));
					ImGui::PopTextWrapPos();
					changed |= ImGui::Checkbox("Spawn", &chaser.Spawn);
					changed |= ImGui::DragInt("After passes", &chaser.AfterPasses, 0.2f, 0, 9999);
					ImGui::SetItemTooltip("The PASSES number on the screen: passes completed in this run. None comes before that. 0: from the start.");
					changed |= ChanceSlider("Chance to come", chaser.Chance);
					ImGui::SetItemTooltip("From then on, each time one is due (Next one after). 50%%: about every second time; otherwise the wait\nstarts again. 100%%: every time.");
					changed |= ImGui::DragFloat("Speed (cm/s)", &chaser.Speed, 5.f, 0.f, 3000.f, "%.0f");
					ImGui::SetItemTooltip("You walk at 600 and dash at 1200; the dead zone moves at its own speed.");
					changed |= ImGui::DragFloatRange2("Spawns behind you (cm)", &chaser.SpawnDistanceMin, &chaser.SpawnDistanceMax, 10.f, 300.f, 20000.f, "min %.0f", "max %.0f");
					ImGui::SetItemTooltip("Random between the two, a little to one side; never behind the dead zone.");
					changed |= ImGui::DragFloatRange2("Next one after (s)", &chaser.RespawnDelayMin, &chaser.RespawnDelayMax, 0.05f, 0.f, 120.f, "min %.1f", "max %.1f");
					ImGui::SetItemTooltip("Random between the two: after its tackle, after falling too far behind, and before the first.");
					changed |= ImGui::DragFloat("Gives up behind (cm)", &chaser.GiveUpDistance, 10.f, 0.f, 30000.f, "%.0f");
					changed |= ImGui::SliderFloat("Reaction", &chaser.ReactionScale, 0.f, 3.f, "x%.2f");
					ImGui::TextDisabled("Its tackle is the ordinary one (Tackles), always, never a fake.");
					if (ImGui::SmallButton("Defaults##chaser"))
					{
						chaser = football::ChaserSettings();
						changed = true;
					}
					if (playing)
					{
						if (ImGui::SmallButton("Send one now"))
						{
							game->RequestChaser();
						}
						const GameManagerComponent::ChaserStats& stats = game->GetChaserStats();
						ImGui::Text("Spawned %d   tackles %d   won %d   dodged %d   missed %d   gave up %d", stats.Spawned, stats.Tackles, stats.Won, stats.Dodged, stats.Missed, stats.GaveUp);
						ImGui::SameLine();
						if (ImGui::SmallButton("Reset##chaserstats"))
						{
							game->ResetChaserStats();
						}
					}
					ImGui::TreePop();
				}
				ImGui::PopID();

				ImGui::SeparatorText("START GAME and FREE PLAY");
				football::PresserSettings& presser = ai.Presser;
				ImGui::PushID("presser");
				if (ImGui::TreeNode("##presser", "Presser (takes you on)%s", presser.Enabled ? "" : "   (off)"))
				{
					ImGui::PushTextWrapPos(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX());
					ImGui::TextDisabled("%s", AiManagerComponent::GetDescription(true, (int)football::EnemyType::Presser));
					ImGui::PopTextWrapPos();
					changed |= ImGui::Checkbox("On", &presser.Enabled);
					ImGui::BeginDisabled(!presser.Enabled);
					changed |= ImGui::DragInt("After passes", &presser.AfterPasses, 0.2f, 0, 9999);
					ImGui::SetItemTooltip("The PASSES number on the screen: passes completed in this run. From then on he comes when a\nteam-mate passes back to you. 0: from the first pass back.");
					changed |= ChanceSlider("Chance to come", presser.Chance);
					ImGui::SetItemTooltip("From then on, each time a team-mate passes back to you. 50%%: about every second time. 100%%: every time.");
					changed |= ImGui::DragFloat("His marker, within (cm)", &presser.MarkerWithin, 10.f, 0.f, 20000.f, presser.MarkerWithin > 0.f ? "%.0f" : "always the nearest");
					ImGui::SetItemTooltip("The one marking the team-mate who passed back to you goes, if he is this close to you. Further off\n(or nobody marks that team-mate) the opponent nearest to you goes instead, so somebody gets to you\nbefore your time is up. 0: always the nearest. Very large: always the marker.");

					ImGui::SeparatorText("He");
					changed |= ImGui::DragFloat("Speed (cm/s)", &presser.Speed, 5.f, 0.f, 3000.f, "%.0f");
					ImGui::SetItemTooltip("You walk at 600 (your dash: Game Manager > Dash). It does not grow with the levels.");
					changed |= ImGui::SliderFloat("Reaction", &presser.ReactionScale, 0.f, 3.f, "x%.2f");
					ImGui::SetItemTooltip("x the level's reaction time: how late he sees what you do.");
					changed |= ImGui::SliderFloat("Reaction at least", &presser.ReactionMin, 0.f, 1.5f, "%.2f s");
					changed |= ImGui::DragFloat("Faces up at (cm)", &presser.StandOff, 5.f, 80.f, 2000.f, "%.0f");
					ImGui::SetItemTooltip("Here he stops running at you and stays that far off, turned to you: in the way of the pass to the\nman he left, or, once another opponent is, moving into the pass you look at (as far as the level\nReads the eyes).");
					changed |= ImGui::DragFloatRange2("Goes in after (s)", &presser.TackleAfterMin, &presser.TackleAfterMax, 0.01f, 0.f, 60.f, "min %.2f", "max %.2f");
					ImGui::SetItemTooltip("Facing up to you this long, at random between the two, then he tackles (Tackles: crouch, lunge,\ngetting up, cooldown).");
					changed |= ImGui::Checkbox("Goes in when you charge a kick", &presser.GoesOnCharge);
					ImGui::SetItemTooltip("He does not wait any longer once he sees you hold the left button.\nThat is what a fake pass (right button) is for.");
					changed |= ImGui::SliderFloat("Fake crouches", &presser.FakeCrouch, 0.f, 1.f, "%.2f");
					ImGui::SetItemTooltip("This share of his crouches are fakes: he rises again instead of going in.");
					changed |= ImGui::SliderFloat("Falls for a fake", &presser.FallsForFake, 0.f, 1.f, "%.2f");
					ImGui::SetItemTooltip("How often. He then jumps in front of the pass that never came: go the other way.\nIf he was crouching to tackle, his lunge goes there.");

					ImGui::SeparatorText("The man he left");
					changed |= ImGui::SliderFloat("Blocks the pass", &presser.BlockPass, 0.f, 1.f, presser.BlockPass > 0.f ? "%.2f" : "runs straight at you");
					ImGui::SetItemTooltip("How far he bends his run into the line of the pass to the team-mate he left, so that you cannot simply\npass back to that free man. 1: all the way into it. 0: straight at you.");
					ImGui::BeginDisabled(presser.BlockPass <= 0.f);
					changed |= ImGui::DragFloat("Watches him for", &presser.WatchFor, 0.01f, 0.f, 5.f, presser.WatchFor > 0.f ? "%.2f s" : "never looks back");
					ImGui::SetItemTooltip("As he sets off he looks back over his shoulder at that man until he has watched him this long, and reads\nfrom it which way and how fast the man is moving. He does not see you meanwhile: that is the moment to pass\nor to go. Turning his head comes on top (Levels > Head turn speed). 0: he never looks back.");
					ImGui::BeginDisabled(presser.WatchFor <= 0.f);
					changed |= ImGui::DragFloat("Predicts ahead", &presser.PredictAhead, 0.01f, 0.f, 5.f, "%.2f s");
					ImGui::SetItemTooltip("He takes that movement this far on, to where the man will be then, and runs into the line of the pass to\nthat spot. Too far and a man who stops or turns gets free. 0: to where the man is now.");
					changed |= ImGui::DragFloat("Looks again every", &presser.LookBackEvery, 0.01f, 0.f, 60.f, presser.LookBackEvery > 0.f ? "%.2f s" : "only as he sets off");
					ImGui::SetItemTooltip("After a look he goes by what he predicted, until the next one this much later. 0: only the first look.");
					ImGui::EndDisabled();
					ImGui::EndDisabled();

					ImGui::SeparatorText("The others meanwhile");
					changed |= ImGui::Checkbox("They change men to cover for him", &presser.OthersShift);
					ImGui::SetItemTooltip("One fewer than the men they mark: everybody moves over to a man near him, nobody runs past you to the\nother side, and one marks two: the one furthest from you outside your view, and one near him.\nOff: they keep their men and cover the gaps, as while somebody sneaks (Enemy team rules).");
					ImGui::BeginDisabled(!presser.OthersShift);
					changed |= ImGui::SliderFloat("Your vision cone", &presser.ViewCone, 0.f, 360.f, presser.ViewCone > 0.f ? "%.0f deg" : "does not matter");
					ImGui::SetItemTooltip("The two men that one of them marks are picked outside this cone round where you look, at the moment the\npresser sets off: the one furthest from you and the one who goes best with him. If there are no such two\n(or somebody would have to run past you for it, as with one on your left and one on your right): the ones\nnearest to its edge. The screen shows about 90 deg. 0: the furthest one, seen or not.");
					changed |= ImGui::SliderFloat("They run up to", &presser.ShiftSpeedScale, 1.f, 3.f, "x%.2f");
					ImGui::SetItemTooltip("Of their speed, until they are near the new man.");
					ImGui::TextDisabled("The one with two men stands between them, by z nearer");
					ImGui::TextDisabled("to the one with fewer opponents near the pass to him");
					ImGui::TextDisabled("(x and y); as many: to the one you look nearer to.");
					changed |= ImGui::SliderFloat("x: angle", &presser.LaneAngle, 0.f, 90.f, "%.0f deg");
					ImGui::SetItemTooltip("An opponent is near the pass to a man when he is at most this far off its direction, seen from\nyou, and ...");
					changed |= ImGui::DragFloat("y: distance (cm)", &presser.LaneDistance, 5.f, 0.f, 10000.f, "%.0f");
					ImGui::SetItemTooltip("... at most this far from its line (from you to that man), measured straight across to the line.");
					float lean = presser.Lean * 100.f;
					if (ImGui::SliderFloat("z: lean", &lean, 50.f, 100.f, "%.0f%%"))
					{
						presser.Lean = lean / 100.f;
						changed = true;
					}
					ImGui::SetItemTooltip("Of the way from the one to the other. 50: the middle. 100: on the one he leans to.");
					changed |= ImGui::DragFloat("Looks every (s)", &presser.LeanEvery, 0.01f, 0.f, 10.f, "%.2f");
					ImGui::EndDisabled();
					ImGui::EndDisabled();
					if (ImGui::SmallButton("Defaults##presser"))
					{
						presser = football::PresserSettings();
						changed = true;
					}
					if (playing)
					{
						ImGui::SameLine();
						ImGui::BeginDisabled(game->GetPresser() >= 0 || game->GetState() != GameManagerComponent::State::PlayerHasBall || game->IsEndlessRun());
						if (ImGui::SmallButton("Send the nearest one now"))
						{
							game->RequestPresser();
						}
						ImGui::EndDisabled();
						const GameManagerComponent::PressStats& stats = game->GetPressStats();
						ImGui::Text("Sent %d   passes into him %d", stats.Sent, stats.Blocked);
						ImGui::Text("Crouches %d   won %d   dodged %d   missed %d", stats.Tackles, stats.Won, stats.Dodged, stats.Missed);
						ImGui::SameLine();
						if (ImGui::SmallButton("Reset##presserstats"))
						{
							game->ResetPressStats();
						}
					}
					ImGui::TreePop();
				}
				ImGui::PopID();
				ImGui::TreePop();
			}

			if (ImGui::TreeNode("Tackles"))
			{
				football::TackleSettings& t = ai.Tackles;
				changed |= ImGui::Checkbox("Opponents tackle", &t.Enabled);
				ImGui::BeginDisabled(!t.Enabled);
				changed |= ImGui::SliderInt("From level", &t.FromLevel, 1, 5);
				ImGui::SetItemTooltip("The first level with tackles (1 = Beginner). ENDLESS always has them.");
				ImGui::TextUnformatted("Who tackles:");
				static const char* const kTypeLabels[football::kEnemyTypeCount] = { "plain", "E1", "E2", "E3", "E4", "chaser", "presser" };
				for (int type = 0; type < football::kEnemyTypeCount; ++type)
				{
					ImGui::SameLine();
					ImGui::PushID(type);
					changed |= ImGui::Checkbox(kTypeLabels[type], &t.ByType[type]);
					ImGui::PopID();
				}

				ImGui::SeparatorText("When");
				changed |= ImGui::SliderFloat("Chance", &t.Chance, 0.f, 1.f, "%.2f");
				ImGui::SetItemTooltip("He goes for it this often when the moment comes (once per moment).");
				changed |= ImGui::SliderFloat("Fake crouches", &t.FakeChance, 0.f, 1.f, "%.2f");
				ImGui::SetItemTooltip("This share of crouches are fakes: he crouches (and you hear the studs) and rises again.");
				changed |= ImGui::DragFloat("On the receive within (cm)", &t.OnReceiveDistance, 5.f, 0.f, 1000.f, "%.0f");
				changed |= ImGui::DragFloat("Receive moment (s)", &t.ReceiveWindow, 0.01f, 0.f, 3.f, "%.2f");
				ImGui::SetItemTooltip("How long after the player receives counts as \"on the receive\".");
				changed |= ImGui::DragFloat("Too close within (cm)", &t.CloseDistance, 5.f, 0.f, 1000.f, "%.0f");
				changed |= ImGui::Checkbox("Only if he saw the player", &t.NeedsToSee);
				ImGui::SetItemTooltip("He must have seen the player in the last quarter second (his own eyes, a reaction\ntime late). Off: he always knows.");

				ImGui::SeparatorText("How");
				changed |= ImGui::DragFloat("Wind-up, level 1 (s)", &t.WindUp, 0.01f, 0.3f, 2.f, "%.2f");
				changed |= ImGui::DragFloat("Wind-up, last level (s)", &t.WindUpHardest, 0.01f, 0.3f, 2.f, "%.2f");
				ImGui::SetItemTooltip("The crouch (the tell) gets shorter level by level, never under 0.3 s.");
				changed |= ImGui::DragFloat("Lunge time (s)", &t.LungeTime, 0.01f, 0.05f, 1.f, "%.2f");
				changed |= ImGui::DragFloat("Lunge distance (cm)", &t.LungeDistance, 5.f, 0.f, 600.f, "%.0f");
				changed |= ImGui::DragFloat("Reach (cm)", &t.Reach, 1.f, 0.f, 200.f, "%.0f");
				ImGui::SetItemTooltip("How far beyond his body his foot gets: the ball within this wins it.");
				changed |= ImGui::DragFloat("Recovery (s)", &t.Recovery, 0.01f, 0.f, 3.f, "%.2f");
				changed |= ImGui::DragFloat("Cooldown (s)", &t.Cooldown, 0.05f, 0.f, 10.f, "%.2f");
				ImGui::EndDisabled();
				ImGui::TextDisabled("The dash's invincibility is on the Player.");

				if (playing)
				{
					ImGui::SeparatorText("Try it (the nearest opponent, while you have the ball)");
					if (ImGui::Button("Tackle now"))
					{
						game->RequestTackle(false);
					}
					ImGui::SameLine();
					if (ImGui::Button("Fake crouch now"))
					{
						game->RequestTackle(true);
					}
					const GameManagerComponent::TackleStats& stats = game->GetTackleStats();
					ImGui::Text("Crouches %d (fakes %d)   won %d   dodged %d   missed %d", stats.Crouches, stats.Fakes, stats.Won, stats.Dodged, stats.Missed);
					ImGui::SameLine();
					if (ImGui::SmallButton("Reset"))
					{
						game->ResetTackleStats();
					}
				}
				ImGui::TreePop();
			}

			if (ImGui::TreeNode("Sneak and steal"))
			{
				football::SneakSettings& n = ai.Sneak;
				ImGui::TextDisabled("An opponent you have not looked at for a while creeps up behind you and pokes the ball away.");
				ImGui::TextDisabled("How long \"a while\" is: Levels > Sneaks up after (E4s: below). One opponent at a time.");
				changed |= ImGui::Checkbox("Opponents sneak up", &n.Enabled);
				ImGui::BeginDisabled(!n.Enabled);

				ImGui::SeparatorText("When");
				changed |= ImGui::DragFloat("Only from within (cm)", &n.Range, 10.f, 0.f, 5000.f, "%.0f");
				ImGui::SetItemTooltip("Further away than this he does not try.");
				changed |= ImGui::SliderFloat("Looking at him within", &n.LookedAtAngle, 5.f, 90.f, "+-%.0f deg");
				ImGui::SetItemTooltip("Your view (scan included) this close to him counts as looking at him.\nHe judges it from what he saw, a reaction time ago.");
				changed |= ImGui::DragFloat("Cooldown (s)", &n.Cooldown, 0.05f, 0.f, 30.f, "%.2f");

				ImGui::SeparatorText("How");
				changed |= ImGui::SliderFloat("Speed", &n.SpeedScale, 0.2f, 3.f, "x%.2f");
				ImGui::SetItemTooltip("Of the opponents' speed, while creeping up into the blind spot behind you.");
				changed |= ImGui::DragFloat("Pokes from (cm)", &n.PokeFrom, 1.f, 50.f, 400.f, "%.0f");
				changed |= ImGui::DragFloat("Poke time (s)", &n.PokeTime, 0.01f, 0.05f, 1.f, "%.2f");
				changed |= ImGui::DragFloat("Poke distance (cm)", &n.PokeDistance, 1.f, 0.f, 300.f, "%.0f");
				changed |= ImGui::DragFloat("Reach (cm)", &n.Reach, 1.f, 0.f, 200.f, "%.0f");
				changed |= ImGui::DragFloat("Recovery (s)", &n.Recovery, 0.01f, 0.f, 3.f, "%.2f");
				changed |= ImGui::Checkbox("A poke you see misses", &n.SeenStealsFail);
				ImGui::SetItemTooltip("Looking at him when he pokes, you shield the ball (the referee's view, not his).");

				ImGui::SeparatorText("Caught looking");
				changed |= ImGui::DragFloat("Tackles at once within (cm)", &n.CommitDistance, 5.f, 0.f, 1000.f, "%.0f");
				ImGui::SetItemTooltip("Caught this close, he goes in with an ordinary tackle (crouch, studs, lunge: Tackles).");
				changed |= ImGui::Checkbox("Further away: keeps going and tackles", &n.KeepGoingWhenCaught);
				ImGui::SetItemTooltip("On: once you have seen him he stops hiding, runs straight at you and tackles when close\n(with the crouch, so you can still dash or pass). Off: he freezes, looks away and goes back.");
				if (n.KeepGoingWhenCaught)
				{
					changed |= ImGui::SliderFloat("Charge speed", &n.ChargeSpeedScale, 0.2f, 3.f, "x%.2f");
					ImGui::SetItemTooltip("Of the opponents' speed (E4s x their own speed too).");
					changed |= ImGui::DragFloat("Gives up after (s)", &n.ChargeTime, 0.05f, 0.f, 30.f, "%.2f");
					ImGui::SetItemTooltip("If he has not got close enough to tackle by then, or you get well away, he goes back to his man.");
				}
				else
				{
					changed |= ImGui::DragFloat("Freezes for (s)", &n.FreezeTime, 0.01f, 0.f, 5.f, "%.2f");
					ImGui::SetItemTooltip("He stops dead and looks away, then goes back to his man.");
				}

				ImGui::SeparatorText("Footsteps");
				changed |= ImGui::Checkbox("You can hear him", &n.Footsteps);
				ImGui::SameLine();
				ImGui::SetNextItemWidth(120.f);
				changed |= ImGui::SliderFloat("Volume", &n.FootstepVolume, 0.f, 1.f, "%.2f");
				ImGui::SetItemTooltip("From where he is: one behind you is heard behind you, louder as he comes.");

				ImGui::SeparatorText("E4 (sneaks up)");
				changed |= ImGui::DragFloat("Goes after (s)", &n.E4After, 0.05f, 0.f, 20.f, n.E4After > 0.f ? "%.2f" : "never");
				ImGui::SetItemTooltip("Every level where the bots move, ENDLESS too.");
				changed |= ImGui::SliderFloat("Range", &n.E4RangeScale, 0.1f, 4.f, "x%.2f");
				changed |= ImGui::SliderFloat("Speed##E4", &n.E4SpeedScale, 0.2f, 3.f, "x%.2f");
				changed |= ImGui::SliderFloat("Cooldown##E4", &n.E4CooldownScale, 0.f, 2.f, "x%.2f");
				ImGui::EndDisabled();

				if (playing)
				{
					ImGui::SeparatorText("Try it (the nearest opponent behind you, while you have the ball)");
					if (ImGui::Button("Sneak now"))
					{
						game->RequestSneak();
					}
					const GameManagerComponent::SneakStats& stats = game->GetSneakStats();
					ImGui::Text("Started %d   caught %d   tackled after being seen %d   gave up %d", stats.Started, stats.Caught, stats.Committed, stats.GaveUp);
					ImGui::Text("Pokes %d   stolen %d   shielded %d   dodged %d   missed %d", stats.Pokes, stats.Won, stats.Shielded, stats.Dodged, stats.Missed);
					ImGui::SameLine();
					if (ImGui::SmallButton("Reset##sneak"))
					{
						game->ResetSneakStats();
					}
				}
				ImGui::TreePop();
			}

			if (ImGui::TreeNode("Fake pass"))
			{
				football::FakePassSettings& f = ai.FakePasses;
				ImGui::TextDisabled("Right click while holding the left button: no kick, but it");
				ImGui::TextDisabled("looked like one. An opponent who was looking may go for it;");
				ImGui::TextDisabled("one who was glancing at his man did not see it.");
				ImGui::TextDisabled("AI debugger: \"fell for the fake pass\".");
				changed |= ImGui::Checkbox("Opponents can fall for it", &f.Enabled);
				ImGui::SetItemTooltip("Off: the right click only calls the kick off.");
				ImGui::BeginDisabled(!f.Enabled);
				changed |= ImGui::SliderFloat("Chance", &f.Chance, 0.f, 1.f, "%.2f");
				ImGui::SetItemTooltip("Each opponent who saw it and is near enough to the pass to go for it (Levels > Intercept range).\nThe presser has his own (Characters > Presser).");
				changed |= ImGui::SliderFloat("Again on the same ball", &f.AgainScale, 0.f, 1.f, "x%.2f");
				ImGui::SetItemTooltip("x this for every fake before it since the ball came to you. 1: they never learn.\nAlso how likely the E3 and the presser are to move the next time you start charging: after a\nfake they may wait for the ball itself.");
				changed |= ImGui::DragFloatRange2("Fooled for (s)", &f.FooledMin, &f.FooledMax, 0.01f, 0.f, 10.f, "min %.2f", "max %.2f");
				ImGui::SetItemTooltip("How long he goes for it before he sees that the ball is still at your feet, at random between the two.");
				ImGui::EndDisabled();
				if (playing)
				{
					const GameManagerComponent::FakeStats& stats = game->GetFakeStats();
					ImGui::Text("Fakes %d   opponents fooled %d", stats.Fakes, stats.Fooled);
					ImGui::SameLine();
					if (ImGui::SmallButton("Reset##fakes"))
					{
						game->ResetFakeStats();
					}
				}
				ImGui::TreePop();
			}

			if (ImGui::TreeNode("Enemy team rules"))
			{
				football::TeamRulesSettings& t = ai.TeamRules;
				ImGui::TextDisabled("The opponents as a team: decided once a frame before they think, handed out as orders.");
				ImGui::TextDisabled("AI debugger (an opponent): Covering, MarkSpot; the tree's \"Cover a gap (team)\" branch.");
				changed |= ImGui::SliderInt("From level", &t.FromLevel, 1, 5);
				ImGui::SetItemTooltip("The first level the opponents play as a team (ENDLESS always does).");
				changed |= ImGui::Checkbox("Cover the gaps", &t.CoverFreeMan);
				ImGui::SetItemTooltip("While one opponent is away sneaking up or tackling, all the others cover as a team: the\nteam-mates round the player, taken in order round him (the widest gap left out), have one gap\nbetween each two neighbours, one per opponent left. Each stands in the middle of one, leaned\naway from the team-mate straight behind the player's view (the pass he is least likely to\nplay): the gaps either side of him lean away from him, and so on round.");
				ImGui::BeginDisabled(!t.CoverFreeMan);
				changed |= ImGui::DragFloat("Lean off the middle (cm)", &t.GapLean, 5.f, 0.f, 2000.f, "%.0f");
				ImGui::SetItemTooltip("How far from the middle of his gap, towards the team-mate away from the one behind the\nplayer (at most to 1 m from that team-mate).");
				changed |= ImGui::SliderFloat("Lean, each gap further", &t.GapLeanFalloff, 0.f, 2.f, "x%.2f");
				ImGui::SetItemTooltip("x this per gap further from the team-mate behind the player. 1: every gap leans the same;\nless: the far gaps nearer their middle; more: the far gaps lean further.");
				ImGui::EndDisabled();
				changed |= ImGui::Checkbox("One attack at a time", &t.OneAttackAtATime);
				ImGui::SetItemTooltip("At most one opponent sneaks up or tackles at once; the rest keep their marks.\nOne who starts in the same moment as another stands down (his crouch becomes a fake).");
				changed |= ImGui::Checkbox("Switch when their men cross", &t.SwitchOnCross);
				ImGui::SetItemTooltip("Two markers close together whose men are on a crossing run with each other swap men\n(once for that run). Then both stand their ground until the new man comes near, instead of\nfollowing their own man through the crossing.");
				ImGui::BeginDisabled(!t.SwitchOnCross);
				changed |= ImGui::DragFloat("Switch when the markers are within (cm)", &t.SwitchWithin, 5.f, 10.f, 5000.f, "%.0f");
				ImGui::SetItemTooltip("The distance between the two markers.");
				changed |= ImGui::DragFloat("Hold until the new man is within (cm)", &t.HoldUntilWithin, 5.f, 10.f, 3000.f, "%.0f");
				ImGui::SetItemTooltip("Of where the marker stands. Then he marks him as usual (also when the crossing run ends).");
				ImGui::EndDisabled();
				changed |= ImGui::Checkbox("Swap marks", &t.SwapMarks);
				ImGui::SetItemTooltip("Two markers whose men have crossed hand them over instead of running across each other.");
				ImGui::BeginDisabled(!t.SwapMarks);
				changed |= ImGui::DragFloat("Swap if it saves (cm)", &t.SwapGain, 10.f, 0.f, 3000.f, "%.0f");
				ImGui::SetItemTooltip("Between the two of them: less and they swap back and forth.");
				changed |= ImGui::SliderFloat("Looks for a swap every (s)", &t.SwapEvery, 0.1f, 3.f, "%.2f");
				ImGui::EndDisabled();
				if (game != nullptr)
				{
					const football::TeamRulesStats& stats = game->GetTeamRulesStats();
					ImGui::Text("This run: %d covers, %d stood down, %d swaps, %d times changed men for a presser", stats.Covers, stats.StandDowns, stats.Swaps, stats.Shifts);
				}
				ImGui::TreePop();
			}

			if (ImGui::TreeNode("Marking"))
			{
				ImGui::TextDisabled("How opponents run to the spot they mark from.");
				changed |= ImGui::Checkbox("Markers brake in time", &ai.Marking.BrakeInTime);
				ImGui::SetItemTooltip("An opponent slows down early enough to stop on his spot, however fast he was running\n(catching up, closing down, stepping into the lane).\nOff: as before. Full speed until 80 cm off it, which a sprint cannot stop in: he runs\npast it and comes back.");
				ImGui::TreePop();
			}

			if (ImGui::TreeNode("Listening"))
			{
				football::ListenSettings& l = ai.Listen;
				ImGui::TextDisabled("A marker not watching his man still hears him go: a moment after his man starts a run,");
				ImGui::TextDisabled("stops or turns, he knows roughly where he is and which way he is going.");
				ImGui::TextDisabled("AI debugger (an opponent): HeardAgo (s since, while it is what he goes by).");
				changed |= ImGui::Checkbox("Markers hear their man's runs", &l.Enabled);
				ImGui::SetItemTooltip("Off: as before. Between glances he only has his guess from the last sighting.");
				ImGui::BeginDisabled(!l.Enabled);
				changed |= ImGui::DragFloat("Told after (s)", &l.Delay, 0.01f, 0.f, 10.f, "%.2f");
				ImGui::SetItemTooltip("After the change of run. Another change before then puts it off again.\nThe opponent marking him hears it (the nearest one, if several).");
				changed |= ImGui::DragFloat("Told again while running every (s)", &l.RepeatEvery, 0.01f, 0.f, 10.f, l.RepeatEvery > 0.f ? "%.2f" : "only changes of run");
				ImGui::SetItemTooltip("While his man keeps on the same run, the marker is told again this often where he has got\nto (at once, no delay), so the spot he marks from keeps up with him instead of trailing\nbehind where he was. 0: only starts, stops and turns are told.");
				changed |= ImGui::SliderFloat("Direction off by up to (deg)", &l.AngleError, 0.f, 180.f, "%.0f");
				changed |= ImGui::DragFloat("Position off by up to (cm)", &l.PositionError, 5.f, 0.f, 3000.f, "%.0f");
				changed |= ImGui::DragFloat("Carries the run on for (s)", &l.GuessAhead, 0.01f, 0.f, 5.f, "%.2f");
				ImGui::SetItemTooltip("How far ahead of where he was told he guesses, the way he was told he went.\nUntil he sees his man again.");
				changed |= ImGui::DragFloat("Running from (cm/s)", &l.RunSpeed, 5.f, 10.f, 2000.f, "%.0f");
				ImGui::SetItemTooltip("Faster than this a team-mate is running; slower, he has stopped (that is heard too).");
				changed |= ImGui::SliderFloat("A turn of at least (deg)", &l.TurnAngle, 5.f, 180.f, "%.0f");
				ImGui::SetItemTooltip("Turning this sharply while running counts as a new run.");
				ImGui::EndDisabled();
				if (game != nullptr)
				{
					ImGui::Text("This run: %d runs heard", game->GetListenTells());
				}
				ImGui::TreePop();
			}

			if (ImGui::TreeNode("AI director"))
			{
				football::EndlessDirectorSettings& d = ai.Director;
				ImGui::TextDisabled("Every few rounds, the opponents made harder where the player is weakest.");
				ImGui::TextDisabled("Only ever harder, a little at a time; for the run only (a new run puts it all back).");
				changed |= ImGui::Checkbox("Director on", &d.Enabled);
				ImGui::SetItemTooltip("In ENDLESS from the start of the run; elsewhere as set below.");
				ImGui::BeginDisabled(!d.Enabled);
				changed |= ImGui::Checkbox("In START GAME", &d.InStartGame);
				ImGui::SameLine();
				changed |= ImGui::Checkbox("In FREE PLAY", &d.InFreePlay);
				ImGui::BeginDisabled(!d.InStartGame && !d.InFreePlay);
				changed |= ImGui::SliderInt("From level", &d.FromLevel, 1, 5);
				ImGui::SetItemTooltip("START GAME and FREE PLAY: it starts to watch, and to change things, on this level.");
				ImGui::EndDisabled();
				changed |= ImGui::DragInt("Rounds per decision", &d.LevelsPerBatch, 0.2f, 1, 100);
				ImGui::SetItemTooltip("A round: the ball comes to the player, he decides, it ends (completed, intercepted, too slow,\ntackled...). After this many the record goes to the AI; its answer is applied when the next\nround starts, and the record starts again from there.");
				changed |= ImGui::SliderInt("Knobs per decision, at most", &d.MaxChanges, 0, 5);
				changed |= ImGui::SliderInt("Steps per knob, at most", &d.MaxStepsPerChange, 1, 5);
				ImGui::SetItemTooltip("Each knob's step is in the table below (e.g. opponents' speed: 10 cm/s). None ever goes\npast its limit. From 30%% of the rounds lost only one step of one knob; from 50%% nothing.");
				changed |= ImGui::Checkbox("Ask the local AI model", &d.UseLlm);
				ImGui::SetItemTooltip("A GGUF model run by llama.cpp on the CPU, in the background. Off, no model file, the\nmodel failing or too slow: the built-in rules decide (the same table).");
				ImGui::BeginDisabled(!d.UseLlm);
				char path[260];
				std::snprintf(path, sizeof(path), "%s", d.ModelPath.c_str());
				if (ImGui::InputText("Model file", path, sizeof(path)))
				{
					d.ModelPath = path;
					changed = true;
				}
				ImGui::SetItemTooltip("From the project folder, e.g. models/qwen2.5-1.5b-instruct-q4_k_m.gguf");
				std::error_code error;
				const bool found = std::filesystem::exists(d.ModelPath, error);
				if (!football::LlmDirector::IsCompiledIn())
				{
					ImGui::TextColored(ImVec4(1.f, 0.75f, 0.3f, 1.f), "Built without llama.cpp (llama-cpp in vcpkg.json): the rules decide.");
				}
				else if (!found)
				{
					ImGui::TextColored(ImVec4(1.f, 0.75f, 0.3f, 1.f), "No file there: the rules decide.");
				}
				changed |= ImGui::SliderInt("CPU threads", &d.Threads, 1, 16);
				changed |= ImGui::DragFloat("Give up after (s)", &d.TimeoutSeconds, 0.5f, 1.f, 300.f, "%.0f");
				changed |= ImGui::DragInt("Answer at most (tokens)", &d.MaxTokens, 1.f, 32, 1000);
				ImGui::EndDisabled();
				ImGui::EndDisabled();

				if (game != nullptr)
				{
					football::EndlessDirector& director = game->GetDirector();
					const char* phases[] = { "recording", "waiting for the AI", "decided: applied when the next round starts" };
					ImGui::SeparatorText("This run");
					ImGui::Text("%s; rounds recorded %d / %d; decisions %d", phases[(int)director.GetPhase()], director.GetLevelsRecorded(),
						std::max(d.LevelsPerBatch, 1), director.GetBatches());
					ImGui::BeginDisabled(!playing || director.GetLevelsRecorded() == 0 || director.GetPhase() != football::EndlessDirector::Phase::Recording);
					if (ImGui::Button("Decide now"))
					{
						director.DecideNow(ai, *game);
					}
					ImGui::EndDisabled();
					ImGui::SetItemTooltip("With the rounds recorded so far (while playing).");
					if (!director.GetLastSummary().empty() && ImGui::TreeNode("Last record"))
					{
						ImGui::TextWrapped("%s", director.GetLastSummary().c_str());
						ImGui::TreePop();
					}
					const football::DirectorDecision& last = director.GetLastDecision();
					if (!last.Source.empty())
					{
						ImGui::Text("Last decision (%s):", last.Source.c_str());
						ImGui::TextWrapped("%s", last.Reason.empty() ? "-" : last.Reason.c_str());
						for (const football::DirectorChange& change : last.Changes)
						{
							ImGui::BulletText("%s: %d step(s)", football::GetKnob(change.Knob).Label, change.Steps);
						}
					}
					if (!director.GetLastAnswer().empty() && ImGui::TreeNode("The AI's answer"))
					{
						ImGui::TextWrapped("%s", director.GetLastAnswer().c_str());
						ImGui::TreePop();
					}
					if (ImGui::TreeNode("Knobs"))
					{
						if (ImGui::BeginTable("##knobs", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV))
						{
							ImGui::TableSetupColumn("Knob");
							ImGui::TableSetupColumn("Now");
							ImGui::TableSetupColumn("Step / limit");
							ImGui::TableSetupColumn("Steps this run");
							ImGui::TableHeadersRow();
							for (int knob = 0; knob < football::GetKnobCount(); ++knob)
							{
								const football::KnobInfo& info = football::GetKnob(knob);
								ImGui::TableNextRow();
								ImGui::TableNextColumn();
								ImGui::TextUnformatted(info.Label);
								ImGui::SetItemTooltip("%s.\nUsed when %s.", info.Effect, info.UseWhen);
								ImGui::TableNextColumn();
								if (football::EndlessDirector::CanTurn(knob, ai, *game) || director.GetStepsTaken(knob) > 0)
								{
									ImGui::Text("%g", football::EndlessDirector::GetKnobValue(knob, ai, *game));
								}
								else
								{
									ImGui::TextDisabled("off / at limit");
								}
								ImGui::TableNextColumn();
								ImGui::Text("%s%g / %g", info.Lower ? "-" : "+", info.Step, info.Limit);
								ImGui::TableNextColumn();
								ImGui::Text("%d", director.GetStepsTaken(knob));
							}
							ImGui::EndTable();
						}
						ImGui::TreePop();
					}
					if (!director.GetHistory().empty() && ImGui::TreeNode("History"))
					{
						for (const football::DirectorHistoryEntry& entry : director.GetHistory())
						{
							ImGui::BulletText("#%d %s: %g -> %g (%d step%s, %s)", entry.Batch, entry.Knob.c_str(), entry.From, entry.To, entry.Steps,
								entry.Steps == 1 ? "" : "s", entry.Source.c_str());
						}
						ImGui::TreePop();
					}
				}
				ImGui::TreePop();
			}

			if (ImGui::TreeNode("Team-mates: crossing runs"))
			{
				football::CrossSettings& x = ai.Cross;
				ImGui::TextDisabled("Two team-mates close together run towards each other and keep going: they cross.");
				ImGui::TextDisabled("Their markers then sort out who takes whom (Enemy team rules > Swap marks).");
				ImGui::TextDisabled("AI debugger (a team-mate): Crossing; the tree's \"Cross with a team-mate\" branch.");
				changed |= ImGui::Checkbox("Team-mates make crossing runs", &x.Enabled);
				ImGui::SetItemTooltip("Plain team-mates, F1s and F2s, while you have the ball, on levels where they move.");
				ImGui::BeginDisabled(!x.Enabled);
				changed |= ImGui::DragFloat("Within (cm)", &x.Within, 10.f, 100.f, 5000.f, "%.0f");
				ImGui::SetItemTooltip("Two team-mates this close may cross.");
				changed |= ImGui::SliderFloat("Chance", &x.Chance, 0.f, 1.f, "%.2f");
				ImGui::SetItemTooltip("Each check, for each pair close enough.");
				changed |= ImGui::DragFloat("Check every (s)", &x.CheckEvery, 0.05f, 0.05f, 30.f, "%.2f");
				changed |= ImGui::DragFloat("A crossing run lasts (s)", &x.RunTime, 0.05f, 0.2f, 30.f, "%.2f");
				ImGui::SetItemTooltip("Each sets off towards the other and keeps going that way, through and past him, this long.\nThen they go back to their play.");
				changed |= ImGui::DragFloat("Before crossing again (s)", &x.Cooldown, 0.1f, 0.f, 60.f, "%.1f");
				ImGui::SetItemTooltip("After a run ends, this long before either can be paired again.");
				changed |= ImGui::SliderFloat("Speed", &x.SpeedScale, 0.5f, 2.5f, "x%.2f");
				ImGui::SetItemTooltip("Of the team's speed.");
				changed |= ImGui::DragFloat("Pass apart (cm)", &x.PassApart, 5.f, 0.f, 1000.f, "%.0f");
				ImGui::SetItemTooltip("Between their two lines: each keeps to his right, so they pass shoulder to shoulder.\n0: straight at each other (they meet head-on in the middle and push).");
				ImGui::EndDisabled();
				if (game != nullptr)
				{
					ImGui::Text("This run: %d crossing runs", game->GetCrossRuns());
				}
				ImGui::TreePop();
			}

			if (ImGui::TreeNode("Team-mates: cuts"))
			{
				football::CutSettings& c = ai.Cuts;
				ImGui::TextDisabled("A plain team-mate or an F2 waits for the man marking him to look away, then runs into space.");
				ImGui::TextDisabled("AI debugger (a team-mate): MarkerWatching, Cutting, CutCount; the tree's \"Cut\" branch.");
				changed |= ImGui::Checkbox("Team-mates cut when their marker looks away", &c.Enabled);
				ImGui::SetItemTooltip("Off: as before. They pick a new spot on a timer (F2s every 1-3 s), whoever is looking.");
				ImGui::BeginDisabled(!c.Enabled);
				changed |= ImGui::DragFloat("Marker within (cm)", &c.MarkerWithin, 10.f, 0.f, 5000.f, "%.0f");
				ImGui::SetItemTooltip("A marker further away than this is not worth waiting for.");
				changed |= ImGui::SliderFloat("He watched me for at least (s)", &c.MinWatched, 0.f, 1.f, "%.2f");
				ImGui::SetItemTooltip("A look that only sweeps past him does not count.\nHow soon he goes after: the team-mate's reaction (Characters: x 0.15 s).");
				changed |= ImGui::SliderFloat("Cut speed", &c.SpeedScale, 0.5f, 2.5f, "x%.2f");
				ImGui::SetItemTooltip("Of the team's speed.");
				changed |= ImGui::SliderFloat("Away from the marker counts", &c.AwayFromMarker, 0.f, 2.f, "x%.2f");
				ImGui::SetItemTooltip("Picking where to go: how much a spot far from his marker is worth, against an open\npassing lane. Spots still in the marker's eyes count less.");
				changed |= ImGui::DragFloat("A cut ends after (s)", &c.MaxTime, 0.05f, 0.1f, 10.f, "%.2f");
				changed |= ImGui::DragFloat("Between one man's cuts (s)", &c.Cooldown, 0.05f, 0.f, 30.f, "%.2f");
				ImGui::SetItemTooltip("After a run he lets his marker's next looks go by for this long.");
				changed |= ImGui::DragFloatRange2("F2 waits at a spot (s)", &c.WaitAtSpotMin, &c.WaitAtSpotMax, 0.05f, 0.f, 10.f, "%.2f", "%.2f");
				ImGui::SetItemTooltip("An F2 who got to his spot stands there this long (at random between the two) before darting on.");
				ImGui::EndDisabled();
				ImGui::TreePop();
			}

			if (ImGui::TreeNode("Thinking"))
			{
				changed |= ImGui::Checkbox("Think in parallel (job system)", &ai.ThinkInParallel);
				if (playing)
				{
					ImGui::Text("Thinking took %.3f ms last frame", game->GetThinkMilliseconds());
				}
				ImGui::TreePop();
			}
			if (game == nullptr)
			{
				ImGui::TextDisabled("No Game Manager in the scene: nothing uses these yet.");
			}
			return changed;
		}
	}

	void RegisterGameInspectors()
	{
		using editor::InspectorContext;
		editor::RegisterInspector<BallComponent>("Ball", [](BallComponent& ball, const InspectorContext&) { return DrawBall(ball); });
		editor::RegisterInspector<BotComponent>("Bot", [](BotComponent& bot, const InspectorContext&) { return DrawBot(bot); });
		editor::RegisterInspector<PlayerComponent>("Player", [](PlayerComponent& player, const InspectorContext&) { return DrawPlayer(player); });
		editor::RegisterInspector<DeadZoneComponent>("Dead Zone", [](DeadZoneComponent& zone, const InspectorContext&) { return DrawDeadZone(zone); });
		editor::RegisterInspector<GameManagerComponent>("Game Manager", [](GameManagerComponent& manager, const InspectorContext& context) { return DrawGameManager(manager, context.SceneToShow); });
		editor::RegisterInspector<AiManagerComponent>("AI Manager", [](AiManagerComponent& ai, const InspectorContext& context) { return DrawAiManager(ai, context.SceneToShow); });
	}
}
