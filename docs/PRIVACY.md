# Privacy

Plynth runs on your computer. Your plans, projects, settings and library stay there. Plynth has no account, no sign in, no analytics, no crash reports sent anywhere and no advertising. It does not collect or send any information about you, your projects or your computer.

## The one thing it does by itself

When you start Plynth installed with `PlynthSetup.exe`, it asks GitHub (and, when GitHub cannot be reached, a release mirror) which Plynth version is the newest. This is the update check. It is a plain request for a public file. Plynth sends no project data, no user name and no list of what is on your computer. As with any web request, the servers see your IP address and the time of the request, and GitHub and the mirror keep their own logs under their own policies. Plynth does not receive them.

The check happens once each time Plynth starts, after the window shows. A copy that was not installed, such as the portable zip or a build from the source, never checks.

The installer asks about this on its Updates page: **Check for a newer Plynth when it starts** is ticked, and you can clear it. The choice is saved as a machine setting, and later updates keep it.

## Turning the check off

Any one of these:

- Clear **Check for a newer Plynth when it starts** in the installer.
- In Plynth, use **Help > Check for updates at start**, or the Updates row of the setup check.
- On the command line, run `plynth settings set --update-check false`.

When it is off, Plynth sends nothing at start. You can still check by hand with **Help > Check for updates**, and Plynth only installs an update when you press Update. Every update is checked against the project's signature before it runs. See the [code signing policy](CODE_SIGNING.md).

## Everything else happens only when you ask

Plynth reaches the internet in these cases, and only after you start the action:

- **Getting Blender for me** downloads Blender from blender.org, and checks the file against the checksum blender.org publishes.
- **Importing a material** from Poly Haven or ambientCG asks that site for the files of the material you named.
- **Importing from BlenderKit** runs your own Blender with your own add-ons and sign in. That add-on talks to BlenderKit, not Plynth. See [Setting up Plynth](SETUP.md).
- **Update Plynth** downloads the installer from the release mirror or from GitHub.
- **Opening a link** in the help or the About page opens your web browser. Plynth itself does not load the page.

Blender and Unreal Engine are programs you run yourself. What they send is under their own policies.

## Where your data is

Settings are in `%APPDATA%\Plynth`. Projects and the library are in the folders you chose in the setup check. Removing Plynth keeps all of them. To remove them, delete those folders.

## Questions

Open an issue on the [Plynth repository](https://github.com/ManideepKadambari-Dev/plynth/issues).
