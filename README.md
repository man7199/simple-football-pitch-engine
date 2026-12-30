# simple-football-pitch-engine

A small DirectX 12 engine in C++20 that renders a grass football pitch, built to run the 3d football game **ScanPass**. The engine (`grassengine`, a static library) handles rendering, grass, scenes, audio, AI, jobs and the editor; 
`ScanPass` is the game that uses it. ScanPass is a 3D football game that focusing on scanning, player has to keep looking around to find the free team-mate and pass before time's up.

Gameplay video on YouTube:

<a href="https://youtu.be/jVS7fA6ROzc"><img src="media/gameplay.jpg" alt="Gameplay video on YouTube" width="480"></a>

## Features

### Scene editor

Built on Dear ImGui, with a hierarchy, inspector, object picking, move / rotate / scale handles and undo. Edit grass parameters and game objects live; scenes are saved as JSON (`scenes/Main.scene.json`).

### GPU-driven grass

Tiles are culled and blades generated on the GPU with ExecuteIndirect, with a compute path (the default) and a mesh shader path for GPUs that support mesh shaders.

![Sliders change the grass live: blade height, tilt, bend, wind strength and sun direction](media/grass.avif)

*Blade height, tilt, bend, wind and sun direction, changed live. 2.7 million blades, about 6.6 ms of GPU time for the whole frame.*

![LOD debug view: coloured bands on the pitch move as the level-of-detail sliders change](media/grass-lod.avif)

*The LOD debug view, one colour per level of detail, while the LOD distance, draw distance, LOD count and blade width are tuned.*

### Football AI

Behaviour-tree bots with perception that mark, close down, intercept, tackle and read where the passer is looking, running on a job system. Trees can be edited in the built-in behaviour tree editor.
4types of teammates AI and opponent AI to represent different types of player.
opponent AI's action is decided by their type + their vision cone + sounds + a team manager.

![an opponent in red follows the team-mate he marks, with a label saying what he is doing](media/ai-marking.avif)

*Marking: the opponent AI in red watches the ball, glances back at his man, and hears him when he changes direction. The pink ring is where he believes his man is. The white ring is where he calculate and predict where he should be to block the passing path.*

![The AI debugger lists every bot's current action while an opponent steals the ball from behind](media/ai-debugger.avif)

*The AI debugger shows what every bot is doing. Team-mates sprint into space when their marker looks away, and an opponent AI see itself out of player's vision cone so it try to steals the ball and success. (Also show a opponent AI type that do not direct block the pass path)*

![First-person play: one opponent presses the player while the others cover the passing lanes](media/ai-team.avif)

*Team level defence: when one of the opponent try to tackle player and left one of the friendly unmarked, other opponent AI immediately try to cover the gap.*

![One opponent presses the player and moves into the pass to the team-mate he was marking, the team-mate turns away, and a second opponent comes across and intercepts](media/ai-press.avif)

*Pressing: one opponent presses the player. From his last look at the team-mate he was marking, he predicts where the team-mate is going and moves to the left to block that pass while pressing. The team-mate notices and changes direction, but another opponent AI has already arrived to cover the empty space and intercepts the pass.*

![Diagram seen from above: the opponent looks back at the team-mate, predicts his position in 0.6 s and blocks the pass to it on his way to the player](media/ai-prediction.svg)

*How he predicts: the opponent looks back at the team-mate for 0.3 s and remembers the position and velocity he saw. From these he works out where the team-mate will be 0.6 s later, runs into the pass to that place and follows it to the player. About every 0.5 s he looks back again and corrects his run.*

![Editable behaviour tree in the editor](media/behaviour-tree.png)

### Local LLM difficulty director

Every 10 rounds (one round is one ball), a local GGUF model reviews how you played (e.g. passing power, scanning frequency) to adjust the ai parameters where you are weakest. It works in every game mode. Without a model it falls back to built-in rules.

The director can ask a local language model how to adjust the difficulty. The model is not in the repository. 
To enable this function: 

1. Download `Qwen3-0.6B-Q8_0.gguf` (639 MB) from [Qwen/Qwen3-0.6B-GGUF](https://huggingface.co/Qwen/Qwen3-0.6B-GGUF). This is the model the saved scene expects.
2. Put it at `assets/models/Qwen3-0.6B-Q8_0.gguf`.
3. To use another model or path, select the AI Manager object and open **AI director** in the Inspector. There you can set the model file and other parameter like timeout time or turn the model off.

The model runs on the CPU in the background so it never takes GPU time from the grass. If there is no model file, the model fails or it takes too long, the built-in rules decide instead.

![The director in the Inspector: the model's last decision, every difficulty knob with its step and limit, and the history of changes](media/llm-director.png)

*After two decisions, the model has raised the opponents' sneaking range and speed and shortened their cooldown, because the player rarely looks behind him.*

### Upgrades

Every 10 completed passes, the game pauses and shows three random upgrades. The player picks one and keeps it until the run ends. There are 14 of them, e.g. passing power, curved passes, dash speed, field of view, scanning speed, team-mate speed and opponent reaction time. Each one is a small step (e.g. +2% running speed), so the player slowly gets better while the director makes the opponents harder.

## Requirements

- Windows 10 or 11.
- A DirectX 12 GPU with Shader Model 6.5 and wave operations.
- Visual Studio 2022 (toolset v143) with the Desktop development with C++ workload and a Windows 10/11 SDK.
- vcpkg with Visual Studio integration enabled.

## Build

1. Clone the repository.
2. Open `grassengine.sln` in Visual Studio 2022.
3. Choose the `Release|x64` or `Debug|x64` configuration. Debug turns on the D3D12 debug layer.
4. Set `ScanPass` as the startup project and build. vcpkg installs the dependencies into `vcpkg_installed/` on the first build.

The output goes to `bin/<Configuration>/`. A post-build step copies `dxcompiler.dll` and `dxil.dll` from the Windows SDK next to the exe, because shaders are compiled at run time.

If you don't want the LLM director, remove `llama-cpp` from `vcpkg.json`. The game still builds and the director uses its built-in rules.

## Running

Run `ScanPass` from Visual Studio. Its working folder is the project folder, where it finds `shaders/`, `scenes/` and `assets/`. It opens in the editor with the saved scene. Press **Ctrl+P** to play.

Per-user settings are saved to `Saved/EngineSettings.json`: the camera and panels when you exit, and the grass, sky, shadow and audio settings when you press **Ctrl+S**. If start-up fails, the reason is in Visual Studio's Output window.

### Exporting a game

**File > Export game...** writes a folder that runs without Visual Studio, with precompiled shaders, the scene, settings and assets, and a `README.txt` for players. A `models/` folder next to `assets/` is copied too. An exported game writes `log.txt` next to the exe if it fails to start.

## Controls

### Playing

| Input | Action |
| --- | --- |
| Mouse | Look |
| W A S D | Move |
| Space | Dash with the ball at your feet (0.5 s at 1.5 times the speed) |
| Hold left click, release | Charge (0.5 s doubles the power) and kick. Look level for a ground pass, look up to lift it |
| Right click while charging | Fake the pass: the ball stays at your feet, and opponents may go for it |
| Q / E | Glance left / right to scan. A pass goes where you look |
| 1 / 2 / 3 | Pick an upgrade (or click it) |
| R | Try again when out of lives |
| Esc | Game menu |

### Editor

| Input | Action |
| --- | --- |
| Right mouse + move | Look around |
| W A S D | Move the camera |
| E / Q | Camera up / down |
| Shift / Ctrl | Move faster / slower |
| Left click | Select an object (drag to move it) |
| Q / W / E / R | Select / move / rotate / scale tool, while the right mouse button is up |
| Drag a handle | Move, rotate or scale the selected object (hold Ctrl to snap) |
| Double-click in the hierarchy | Focus the camera on the object |
| Del | Delete the selected object |
| Ctrl+D | Duplicate the selected object |
| Ctrl+Z | Undo a scene change (the last 3) |
| Ctrl+S | Save the scene and settings |
| Ctrl+P | Play / stop |
| Esc | Quit (in play mode it opens the game menu) |
| Tab | Hide / show the editor |
| F1 or F11 | Full screen |
| F2 | Performance overlay (also in an exported game) |
| F3 | AI debug view in 3D |
| G | Grass on / off |
| M | Switch between the compute and mesh shader grass paths |
| L | Cycle debug views (LOD, tiles, normals, shadow cascades) |
| F | Freeze culling |
| R | Reload shaders (outside play mode) |
| V | VSync on / off |
| H | Print the controls to the log |

## Credits

### Assets

- Player model: [Universal Base Characters](https://quaternius.com/packs/universalbasecharacters.html) by Quaternius (CC0).

### Libraries

- [Dear ImGui](https://github.com/ocornut/imgui) (MIT)
- [llama.cpp](https://github.com/ggml-org/llama.cpp) (MIT)
- [cgltf](https://github.com/jkuhlmann/cgltf) (MIT)
- [nlohmann/json](https://github.com/nlohmann/json) (MIT)

### References

- Eric Wohllaib, "Procedural Grass in 'Ghost of Tsushima'", GDC 2021: the basis of the grass system (https://www.youtube.com/watch?v=Ibe1JBF5i5Y)
- Krzysztof Narkowicz's fit of the ACES curve: tone mapping
- Real player data for the bots :
  - Top speed: defenders 9.63 &plusmn; 0.35 m/s, midfielders 9.37 &plusmn; 0.43 m/s, forwards 9.83 &plusmn; 0.32 m/s, measured in matches on 16 players of a Premier League club. Ronan Kavanagh et al., ["The relationships between distances covered above generic and relative speed thresholds by male soccer players in English Premier League matches across two competitive seasons"](https://doi.org/10.5114/biolsport.2024.135416), Biology of Sport 41(4), 2024
  - Reaction time: 0.357 &plusmn; 0.034 s. J. W. Roberts, A. J. Strudwick and S. J. Bennett, ["Visual Function of English Premier League Soccer Players"](https://researchonline.ljmu.ac.uk/id/eprint/6266/), Science and Medicine in Football 1(2), 2017
