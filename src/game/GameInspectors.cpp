#include "game/GameInspectors.h"

#include "editor/ComponentInspector.h"
#include "game/BallComponent.h"
#include "game/BotComponent.h"
#include "game/DeadZoneComponent.h"
#include "game/GameManager.h"
#include "game/PlayerComponent.h"
#include "scene/Scene.h"

#include "imgui.h"

#include <cmath>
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
			ImGui::SeparatorText("Dash (Space, with the ball)");
			changed |= ImGui::DragFloat("Dash speed", &player.DashSpeedScale, 0.01f, 1.f, 4.f, "x%.2f");
			changed |= ImGui::DragFloat("Dash time", &player.DashTime, 0.01f, 0.1f, 3.f, "%.2f s");
			changed |= ImGui::DragFloat("Dash invincibility", &player.DashInvulnerableTime, 0.01f, 0.f, 1.f, "%.2f s");
			ImGui::SetItemTooltip("The start of a dash a tackle cannot win the ball (a dodge's invincibility frames). 0: off.");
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
			ImGui::SetItemTooltip("For testing the later levels. 1 is the real start.");
			changed |= ImGui::Checkbox("Start in the main menu", &manager.StartInMenu);
			ImGui::SetItemTooltip("Off: Play goes straight into the drill.");
			changed |= ImGui::Checkbox("Hide scene bots while playing", &manager.HideSceneBots);
			ImGui::SetItemTooltip("The bots placed in the editor (the templates too) disappear while playing;\nonly the spawned ones are on the pitch.");

			if (ImGui::TreeNode("Teams and layout"))
			{
				changed |= ImGui::SliderInt("Team-mates", &manager.NumTeammates, 1, 11);
				changed |= ImGui::SliderInt("Opponents", &manager.NumOpponents, 0, 11);
				ImGui::SetItemTooltip("One more joins on level 4. Never more than there are team-mates.");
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
			if (ImGui::TreeNode("AI"))
			{
				ImGui::TextDisabled("How sharp the opponents are on each level (the AI debugger shows them think).");
				static const char* const kLevelNames[5] = { "1 Beginner", "2 Amateur", "3 Semi-Pro", "4 Professional", "5 Championship" };
				for (int level = 0; level < 5; ++level)
				{
					football::AiProfile& profile = manager.AiLevels[level];
					ImGui::PushID(level);
					if (ImGui::TreeNode(kLevelNames[level]))
					{
						changed |= ImGui::SliderFloat("Reaction time (s)", &profile.ReactionTime, 0.f, 1.f, "%.2f");
						ImGui::SetItemTooltip("They see the world as it was this long ago.");
						changed |= ImGui::SliderFloat("Vision (+- deg)", &profile.VisionHalfAngle, 10.f, 180.f, "%.0f");
						changed |= ImGui::SliderFloat("Shoulder check every (s)", &profile.ShoulderCheckInterval, 0.3f, 10.f, "%.1f");
						ImGui::SetItemTooltip("How often a marker glances at the man behind him. In between, he goes by where he last saw him.");
						changed |= ImGui::SliderFloat("Reads the eyes", &profile.ReadTheEyes, 0.f, 1.f, "%.2f");
						ImGui::SetItemTooltip("How far a marker steps into the lane when the passer looks at his man.");
						changed |= ImGui::DragFloat("Intercept range (cm)", &profile.InterceptRange, 5.f, 0.f, 3000.f, "%.0f");
						changed |= ImGui::DragFloat("Team-mates look for space within (cm)", &profile.GetOpenRadius, 5.f, 0.f, 2000.f, "%.0f");
						if (ImGui::Button("Defaults"))
						{
							profile = football::GetDefaultProfile(level);
							changed = true;
						}
						ImGui::TreePop();
					}
					ImGui::PopID();
				}
				changed |= ImGui::Checkbox("Bot characters (random per run)", &manager.BotTypes);
				ImGui::SetItemTooltip("Team-mates: F1 shields, F2 darts about, F3 runs one way, F4 arms crossed.\nOpponents: E1 side trap, E2 on the lane but slow, E3 hides behind.\nOff: everyone plays the plain way. The AI debugger shows who is what.");
				changed |= ImGui::Checkbox("Think in parallel (job system)", &manager.ThinkInParallel);
				int seed = (int)manager.RandomSeed;
				if (ImGui::InputInt("Random seed (0: new every time)", &seed))
				{
					manager.RandomSeed = (unsigned)std::max(seed, 0);
					changed = true;
				}
				if (manager.IsReady())
				{
					ImGui::Text("Thinking took %.3f ms last frame", manager.GetThinkMilliseconds());
				}
				ImGui::TreePop();
			}
			if (ImGui::TreeNode("Tackles"))
			{
				football::TackleSettings& t = manager.Tackles;
				changed |= ImGui::Checkbox("Opponents tackle", &t.Enabled);
				ImGui::BeginDisabled(!t.Enabled);
				changed |= ImGui::SliderInt("From level", &t.FromLevel, 1, 5);
				ImGui::SetItemTooltip("The first level with tackles (1 = Beginner). ENDLESS always has them.");
				ImGui::TextUnformatted("Who tackles:");
				static const char* const kTypeLabels[football::kEnemyTypeCount] = { "plain", "E1", "E2", "E3" };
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

				if (scene.IsPlaying())
				{
					ImGui::SeparatorText("Try it (the nearest opponent, while you have the ball)");
					if (ImGui::Button("Tackle now"))
					{
						manager.RequestTackle(false);
					}
					ImGui::SameLine();
					if (ImGui::Button("Fake crouch now"))
					{
						manager.RequestTackle(true);
					}
					const GameManagerComponent::TackleStats& stats = manager.GetTackleStats();
					ImGui::Text("Crouches %d (fakes %d)   won %d   dodged %d   missed %d", stats.Crouches, stats.Fakes, stats.Won, stats.Dodged, stats.Missed);
					ImGui::SameLine();
					if (ImGui::SmallButton("Reset"))
					{
						manager.ResetTackleStats();
					}
				}
				ImGui::TreePop();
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
				changed |= ImGui::Checkbox("FREE PLAY on the endless field", &manager.FreePlayEndless);
				ImGui::SetItemTooltip("On: free play has no edge and no painted lines; between stands they repeat\nStands ahead far both ways, and you and the ball stay between them.\nOff: free play on the pitch.");
				ImGui::TextDisabled("The sun ahead of the run: Grass and rendering, Sun and sky.");
				ImGui::TextDisabled("Zone speed and start distance: on the Dead Zone object.");
				ImGui::TreePop();
			}
			if (ImGui::TreeNode("Player and scan"))
			{
				changed |= ImGui::SliderFloat("Scan angle", &manager.ScanAngle, 10.f, 120.f, "%.0f deg");
				changed |= ImGui::SliderFloat("Scan speed", &manager.ScanSpeed, 1.f, 30.f);
				changed |= ImGui::DragFloat("Eye height (cm)", &manager.EyeHeight, 1.f, 50.f, 250.f, "%.0f");
				changed |= ImGui::DragFloat("Ball distance (cm)", &manager.HoldDistance, 1.f, 20.f, 200.f, "%.0f");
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
	}

	void RegisterGameInspectors()
	{
		using editor::InspectorContext;
		editor::RegisterInspector<BallComponent>("Ball", [](BallComponent& ball, const InspectorContext&) { return DrawBall(ball); });
		editor::RegisterInspector<BotComponent>("Bot", [](BotComponent& bot, const InspectorContext&) { return DrawBot(bot); });
		editor::RegisterInspector<PlayerComponent>("Player", [](PlayerComponent& player, const InspectorContext&) { return DrawPlayer(player); });
		editor::RegisterInspector<DeadZoneComponent>("Dead Zone", [](DeadZoneComponent& zone, const InspectorContext&) { return DrawDeadZone(zone); });
		editor::RegisterInspector<GameManagerComponent>("Game Manager", [](GameManagerComponent& manager, const InspectorContext& context) { return DrawGameManager(manager, context.SceneToShow); });
	}
}
