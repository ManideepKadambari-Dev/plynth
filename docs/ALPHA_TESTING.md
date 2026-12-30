# Alpha testing

Thank you for trying Plynth. This is an alpha: it works end to end, but you will find rough edges. Your reports decide what gets fixed first. Plan on about 30 minutes.

## What you need

- Windows 10 or 11, 64-bit.
- Blender 4.2 or newer. The installer can get it for you.
- Unreal Engine 5 is optional. Without it you export a GLB instead.

## 1. Install

1. Download the installer from the [latest release](https://github.com/ManideepKadambari-Dev/plynth/releases/latest).
2. The installer is not signed yet, so Windows may show a blue "Windows protected your PC" box. Click **More info**, check the publisher and file name, then click **Run anyway**.
3. When Plynth starts, the setup check opens. Create the library and projects folders, then press **Continue**. See [Getting started](GETTING_STARTED.md) if anything is not found.

## 2. The five tasks

Note roughly how long each one takes and where you got stuck.

1. **Open a sample.** On the home screen, open the Modern Villa or the Apartment sample.
2. **Build it.** Press **Build** and look at the result in the 3D view.
3. **Your own plan.** Start a new project from a floor plan image of your own. Detect the walls, fix anything that is wrong, add rooms and a few doors, then build.
4. **Export.** Export a GLB from the Export page, or press **Send to Unreal** with an Unreal project open. Open the result in your engine or in Blender.
5. **Optional: command line.** Build the same project with `plynth build`, or let an AI coding assistant you already use drive it. See [Using Plynth with an AI assistant](AI_INTEGRATION.md).

## 3. Tell us how it went

Fill in the [alpha feedback form](https://github.com/ManideepKadambari-Dev/plynth/issues/new?template=alpha_feedback.yml). It asks:

- Did it install and start? Did anything crash?
- How many minutes from install to your first 3D building?
- Which task stopped you, and what happened?
- What would make you use Plynth in a real project?
- One thing you would remove, and one thing you would add.

If a build or export failed, attach the log. Plynth names the log file in the error. The build and the export put their problems in `build\build.json` and `export\export_report.json`, and sends to Unreal write `build\links\unreal\editor.log`. An import that uses Blender writes a `blender.log` next to its work.

Your plan image and project stay on your PC. Plynth has no analytics and sends no crash reports, so we only learn about a problem when you tell us. The one request it makes by itself is the update check at start. See [Privacy](PRIVACY.md).

## Known issues in this alpha

The open issues on GitHub list what we already know about. If yours is there, a short comment with your case still helps.
