<p align="center">
  <img src="app/resources/logo.png" alt="Plynth logo" width="120">
</p>

<h1 align="center">Plynth</h1>

<p align="center"><b>Plynth is in alpha.</b> It works end to end, but expect rough edges and changes between releases.</p>

<p align="center">
  <b>From a floor plan image to a game-ready 3D building for Unreal Engine, built in Blender.</b><br>
  Draw or detect the plan, press Build, check the result, then export it or send it into your Unreal project.
</p>

<p align="center">
  <a href="https://github.com/ManideepKadambari-Dev/plynth/actions/workflows/build.yml"><img src="https://github.com/ManideepKadambari-Dev/plynth/actions/workflows/build.yml/badge.svg" alt="Build status"></a>
  <a href="https://github.com/ManideepKadambari-Dev/plynth/releases/latest"><img src="https://img.shields.io/github/v/release/ManideepKadambari-Dev/plynth?include_prereleases&label=release" alt="Latest release"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-GPL--3.0--or--later-blue" alt="License: GPL-3.0-or-later"></a>
  <img src="https://img.shields.io/badge/platform-Windows%2010%20%7C%2011-0078D6" alt="Platform: Windows 10 and 11">
</p>

<p align="center">
  <a href="#how-it-works">How it works</a> |
  <a href="#why-plynth">Why Plynth</a> |
  <a href="#features">Features</a> |
  <a href="#install">Install</a> |
  <a href="#command-line-and-automation">Command line</a> |
  <a href="#new-in-055">New in 0.5.5</a> |
  <a href="#what-is-coming">What is coming</a> |
  <a href="#documentation">Docs</a> |
  <a href="#support-plynth">Support</a>
</p>

| Morning in Unreal Engine 5 | Night in Unreal Engine 5 |
| --- | --- |
| <img src=".github/readme/villa-morning.jpg" alt="The Modern Villa sample in soft morning sun with a car parked by a path to the gate"> | <img src=".github/readme/villa-night.jpg" alt="The Modern Villa sample at night with warm rooms, gate lights and a lit path"> |

<p align="center"><sub>The Modern Villa sample, built and furnished with Plynth using BlenderKit materials and furniture, then sent to Unreal Engine 5. The forest, fog, moon and two spotlights were set up in Unreal for these renders.</sub></p>

<p align="center">
  <img src=".github/readme/plynth-demo.gif" alt="A floor plan image, the walls, doors and rooms Plynth reads from it, the house built in 3D, and the same house rendered in Unreal Engine in the morning and at night" width="100%">
</p>

## How it works

1. **Load a plan.** Open a PNG, JPEG or BMP floor plan and set the scale by clicking both ends of a length you know.
2. **Detect or draw the walls.** Sliders find the walls in the image and you fix the result by hand. Or draw them yourself.
3. **Add rooms and openings.** Rooms get names, types and areas. Doors, windows and gaps go into the walls.
4. **Furnish.** Place furniture, lights, stairs, roofs and materials from the catalogs, or furnish a room in one step.
5. **Build.** One click. Blender runs in the background with no window and makes the geometry, materials and collision.
6. **Check.** Look at the building in the 3D view and read the quality checks: scale, naming, UVs, textures, triangles and more.
7. **Export or send to Unreal.** Write an FBX or a GLB, or send the building straight into the Unreal project you have open.

| | | |
|:---:|:---:|:---:|
| <img src=".github/readme/stage-1.jpg" alt="Plynth's plan view with only the walls of the cottage drawn"> | <img src=".github/readme/stage-2.jpg" alt="The plan with rooms named and measured, and the doors and windows placed"> | <img src=".github/readme/stage-3.jpg" alt="The plan with every piece of furniture, the lights and the porch columns and railings placed"> |
| **Walls.** Drawn, or detected from the image. | **Rooms, doors and windows.** | **Furniture, lights, columns and railings.** |
| <img src=".github/readme/stage-4.jpg" alt="Plynth's own 3D view of the built cottage with its roof and dormer"> | <img src=".github/readme/stage-5.jpg" alt="The built cottage seen from above with the roof hidden, showing every furnished room"> | <img src=".github/readme/stage-6.jpg" alt="The finished cottage rendered in its garden"> |
| **Built.** Plynth's own 3D view. | **Every room inside.** The same build, roof hidden. | **Finished.** Exported, or rendered. |

The plan is kept in metres in a plain JSON project. You install Blender once. Plynth finds it and runs it for you.

## Why Plynth

- **Finished buildings, not blockouts.** Walls with cut openings, doors and windows, floors, ceilings, stairs, roofs, trim, furniture, materials and collision come out of one build.
- **Every part can be yours.** Columns, pergolas, awnings, frames, bands, cornices, doors, windows, stairs, railings and furniture can each be swapped for a model from your own library. Plynth's own part is the fallback when no model is set or it cannot fit.
- **Checked before it is written.** Quality checks cover scale, transforms, naming, UVs, texture sharpness, triangles and materials, and `plynth check` scores an export against a quality target.
- **FBX and GLB.** A plain FBX any 3D tool can open, or one GLB with its materials and textures inside.
- **Lighter exports with the same look.** Repeated items share one mesh, equal materials and pictures are written once, and nothing visible changes.
- **A shared Unreal library.** One master material, material instances, and every shared asset and texture go once into `Content/Plynth/Library/`. A second building sends only what is new.
- **Nanite ready.** Building meshes are split by floor and arrive in Unreal with Nanite on, at full detail.

## Features

| Area | What you get |
|---|---|
| **Plan** | Wall, door, window and room detection from the image. Snapping while you draw, curved walls, rounded corners and a wall view to see each wall from the side. |
| **Building** | Several floors, basements, double height rooms and atria. Straight, L shape, U shape and spiral stairs, ramps and lifts. Twenty-one roof types, from flat, gable and hip to mansard, butterfly, dome and green roofs, with dormers. |
| **Outside** | Decks, terraces, outside steps, railings in six styles, canopies, pergolas, awnings, cladding, half-timber framing, log walls, and a site with ground, paths, fences, walls and gates. |
| **Inside** | False ceilings with coves and coffers, ceiling fixtures, light strips, trim, interior styles and one-step room furnishing. |
| **Assets and materials** | A catalog of your own models with thumbnails, in a library folder you control. Materials with different looks for the inside and outside of a wall. Optional imports from BlenderKit and Fab with your own account, and from Poly Haven and ambientCG. |
| **3D view** | A real-time view of the build with sun, sky and time of day. Orbit it, or fly through it with W, A, S, D. Rebuilds redo only what changed. |
| **Export** | One file, grouped files or a modular kit. One named material slot for every wall side and part. A game budget, quality targets and optional gameplay data as JSON. |
| **Unreal Engine link** | `SM_` names, `UCX_` collision, adjustable material instances, lightmap UVs, doors and windows that swing, and a starter level. Your moves in Unreal are kept on later sends. Works with Unreal Engine 5.8 or newer, tested headless against 5.8. |

| | |
|:---:|:---:|
| <img src=".github/readme/detect.png" alt="Wall detection on a sample plan: the proposed walls, doors and windows drawn in blue over the drawing, with the detection sliders beside it"> | <img src=".github/readme/cottage-living.jpg" alt="The cottage living room with a sofa, an armchair, a rug, a round coffee table, plants and a floor lamp"> |
| Detect walls, doors, windows and rooms from a plan image. | A living room built and furnished with Plynth. |
| <img src=".github/readme/cottage-kitchen.jpg" alt="The cottage kitchen with a green kitchen run, a steel fridge and a wooden dining set"> | <img src=".github/readme/cottage-hall.jpg" alt="The cottage hall with a wooden front door, a hallway table and a view into the living room"> |
| The kitchen. | The hall, looking into the living room. |
| <img src=".github/readme/assets.png" alt="The Assets window with the sample furniture models and their thumbnails"> | <img src=".github/readme/export.png" alt="The Export window with every quality check passed"> |
| The assets catalog. | Quality checks before the file is written. |

The rooms were rendered in Blender from Plynth's build. Only the camera, the lights and the world outside were added for the pictures.

<p align="center">
  <img src=".github/readme/plynth.gif" alt="The Plynth window working on the House sample: the plan image, the detected walls, both floors with rooms and furniture, the built house in the 3D view with and without its roof, and the Export window" width="100%">
  <br>
  <sub>The House sample in Plynth 0.5.0: the plan image, walls detected, rooms and furniture on both floors, the built house in the 3D view, and the Export window.</sub>
</p>

## Install

Get the latest version from the [releases page](https://github.com/ManideepKadambari-Dev/plynth/releases/latest).

| Download | What it is |
|---|---|
| `PlynthSetup.exe` | The installer. For your user only, no administrator rights. Adds a Start menu entry and puts `plynth` on your command line path. |
| `Plynth-<version>-windows-x64.zip` | The portable copy. Unpack it anywhere and run `plynth.exe`. |

You need:

- Windows 10 or 11, 64-bit.
- [Blender](https://www.blender.org/download/) 4.2 or newer. Plynth uses an installed one when it finds it. If there is none, press **Get Blender for me** and Plynth downloads the official portable Blender from blender.org (about 400 MB).
- The Microsoft Visual C++ runtime (x64), if your PC does not have it yet. The installer links to Microsoft's page.
- Unreal Engine 5.8 or newer with the Python Editor Script Plugin, only if you use the Unreal Engine link.

[Setting up Plynth](docs/SETUP.md) explains the setup check, Blender and the library folder.

The program is not code signed yet, so Windows SmartScreen may warn the first time: choose "More info", then "Run anyway". An installed copy can update itself from Help, Check for updates, and every update is checked against a signature before it runs.

### First building in five minutes

1. Start Plynth and follow the setup check.
2. Open the **Catalog** menu and choose **Add the sample items**.
3. On the home screen, click **House** under **Sample projects**.
4. Press **Build**, or Ctrl+B. The 3D view opens when the building is ready.
5. Press **Export**, or Ctrl+E, or use the Unreal Engine link in the Export window.

[Getting started](docs/GETTING_STARTED.md) walks through a sample and your own drawing in about ten minutes.

## Command line and automation

Everything the app does is also a `plynth` command, so a building can be made, checked and exported without the window. The command line is built for scripts, automation and coding assistants you run yourself. See [docs/AI_INTEGRATION.md](docs/AI_INTEGRATION.md) for those.

From a plan image to a build and a picture of it:

```
plynth project new --project House --image plans\house-ground.png --name House
cd House
plynth scale set --pixels-per-metre 100
plynth detect --apply
plynth room find
plynth build
plynth render --yaw 135 --pitch 25 --out renders\back.png
```

Swap one of Plynth's parts for a model from your library, and go back:

```
plynth part asset c1 --asset round_column
plynth part asset c1 --asset none
```

Export, score the export and send it to Unreal:

```
plynth export --format glb
plynth check --target mobile
plynth link unreal send
```

Every command answers with one line of JSON on standard output:

```json
{"ok":true,"command":"samples open","result":{"id":"apartment","project_folder":"D:/Work/Apartment"}}
```

A refusal has `"ok":false` and an error with a short `code` a program can test and a plain sentence for a person:

```json
{"ok":false,"command":"wall add","error":{"code":"not_found","message":"There is no point p9."}}
```

An edit session lets the app and a script work on the same project without overwriting each other. The [command line guide](docs/CLI_GUIDE.md) lists every command, option, answer and error code, and `plynth help` prints the same list for the installed version.

## New in 0.5.5

Plynth 0.5.5 is the first alpha. The version number stays 0.5.5. The app, the installer and the update dialog now say "alpha".

- **Fewer, cheaper meshes in Unreal.** A send makes one glass mesh for the building and cuts each floor's shell into walls, floors and ceilings. Glass no longer draws a second time for refraction, and small props stay out of Lumen's distance fields (`--cheap-small-props`).
- **Shared materials.** Equal materials of different buildings use one material instance and one texture set in `Plynth/Shared`.
- **Windows light up at night.** Fake interiors and far glass pick a lit or dark room for each window. Set `NightAmount` in `MPC_Plynth` from 0 to 1.
- **A two step far chain.** Far buildings show their far version up to 512 m, then one simplified mesh for each 1 km cell.
- **Optional packed level** for static buildings (`--packed-level`).
- **Thin wall notes.** A send names the walls thinner than 0.10 m, where light may leak in Unreal Engine.

The full list is in the [release notes](https://github.com/ManideepKadambari-Dev/plynth/releases/latest).

## New in 0.5.4

- **Style presets with weathering and decals.** A style can set the weathering, lay dirt and leak decals and set the wear and dirt of each copy in Unreal. Applying another style replaces the decals the first one laid and keeps the ones you placed.
- **Faster exports after a small change.** Files and pictures that did not change are copied from the last export, and FBX files are the same bytes every time for the same building. A sync imports only what changed.
- **Insides in their own Blueprint.** With the inside split off, Unreal keeps it in `BP_<Building>_Interior`, one copy for each placed building, on a shared World Partition data layer.
- **Leaner far versions.** The far version leaves out the inside, door and window leaves hide at the far distance, and the HLOD mesh is the far version alone.
- **Smaller fixes.** Equal parts merge into one mesh wherever they stand, decals are sharp up close, a send to Unreal warns about the light budget, and the installer lets you turn the update check off. The code signing policy and privacy pages are new.

The full list is in the [release notes](https://github.com/ManideepKadambari-Dev/plynth/releases/latest).

## What is coming

Plynth is an alpha. These are the next steps. Plans can change.

- **Later.** A Unity export.

Planned work and known problems are in the [issues](https://github.com/ManideepKadambari-Dev/plynth/issues) and [milestones](https://github.com/ManideepKadambari-Dev/plynth/milestones). Every release opens projects saved by older releases and keeps your old files in a backup folder (see [Compatibility](docs/COMPATIBILITY.md)). Keep a copy of projects you care about.

## Documentation

The same pages open inside the app with F1.

| Page | What it covers |
|---|---|
| [Getting started](docs/GETTING_STARTED.md) | From install to your first export. |
| [Alpha testing](docs/ALPHA_TESTING.md) | Five tasks to try and what to tell us. |
| [User guide](docs/USER_GUIDE.md) | Every screen and feature. |
| [Keyboard shortcuts](docs/SHORTCUTS.md) | Keys and mouse actions. |
| [Command line guide](docs/CLI_GUIDE.md) | Every command and its answer. |
| [Setting up Plynth](docs/SETUP.md) | The setup check, Blender and the library. |
| [Writing generators](docs/GENERATORS.md) | Add generators, opening shapes, importers and material importers. |
| [Coding assistants](docs/AI_INTEGRATION.md) | Drive Plynth from an assistant you run yourself. |
| [Compatibility](docs/COMPATIBILITY.md) | What each release promises about older projects. |
| [Code signing policy](docs/CODE_SIGNING.md) | Who signs the Windows programs and how. |
| [Privacy](docs/PRIVACY.md) | What Plynth sends and how to turn the update check off. |

## Support Plynth

Plynth is free and open source, and it stays that way. If it saves you time, you can [sponsor its development on GitHub](https://github.com/sponsors/ManideepKadambari-Dev). Sponsorship pays for build and test hardware and for the time to fix bugs and add what people ask for.

### Sponsors

<!-- sponsors:start -->
No sponsors yet. Yours could be the first name here.
<!-- sponsors:end -->

## Contributing

Bug reports, ideas and pull requests are welcome. [CONTRIBUTING.md](CONTRIBUTING.md) covers what to install, how a change is checked and the rules the code follows.

New here? Start with an issue labelled [good first issue](https://github.com/ManideepKadambari-Dev/plynth/labels/good%20first%20issue), or ask in [Discussions](https://github.com/ManideepKadambari-Dev/plynth/discussions). Your first pull request asks you to agree to the [Contributor License Agreement](CLA.md) once. Security problems go through the private report described in [SECURITY.md](SECURITY.md), not a public issue.

To report a bug, [open an issue](https://github.com/ManideepKadambari-Dev/plynth/issues/new/choose) with the Plynth version (Help, About Plynth, or `plynth version`), the steps, what you expected and what happened. A project or plan image that shows the problem helps a lot.

### Building from source

You need Visual Studio 2026 with the "Desktop development with C++" workload, Git, vcpkg with `VCPKG_ROOT` set, and Qt 6.8 with the MSVC 64-bit kit with `QTDIR` set to the kit folder, for example `C:\Qt\6.8.3\msvc2022_64`. Restart any open terminal or Visual Studio after setting the variables.

**In Visual Studio:** File > Open > Folder, pick the repository folder, choose the `msvc` configure preset and the Debug configuration, choose `plynth.exe` as the startup item and press F5.

**From the Developer PowerShell for Visual Studio:**

```
cmake --preset msvc
cmake --build --preset debug
ctest --preset debug
```

From any other terminal, put `tools\msvc-env.cmd` in front of each command. It loads the Visual Studio environment, then runs the command at low CPU priority with at most 6 build threads:

```
tools\msvc-env.cmd cmake --preset msvc
tools\msvc-env.cmd cmake --build --preset debug
```

The first configure downloads and builds the vcpkg packages, so it takes a few minutes. One of them, libvterm (used by the built-in terminal), comes from the overlay port in `ports/`, which vcpkg finds through `vcpkg-configuration.json`. To build in another folder, add `-B out/build/<name>` to the configure command.

The app is built to `out/build/msvc/app/Debug/plynth.exe`. Next to it is `plynth.com`, a small console program with the same command line. Use it from a terminal so the answer is printed before the prompt returns.

### Screenshots of the window

`plynth.exe --screenshot <file> --size <WxH>` opens the window, saves a PNG of it at that size and exits:

```
plynth.exe --screenshot window.png --size 1280x720
```

Add `--screenshot-window <name>` to save a picture of one of the app's own windows instead: `assets`, `materials`, `sources`, `material-import`, `build` or `export`. That picture has the window's own size, or the size `--window-size <WxH>` gives. `--panel closed` takes the picture with the Properties panel closed.

## License

- The code is free software under the GNU General Public License, version 3 or later. See [LICENSE](LICENSE).
- The sample plans, models, materials and projects in `samples/` are CC0 1.0. See [samples/LICENSE](samples/LICENSE).
- The logo and the program icon are not CC0 and are not part of the samples.
- The libraries Plynth uses and their licenses are listed in [THIRD_PARTY_NOTICES.md](licenses/THIRD_PARTY_NOTICES.md).
