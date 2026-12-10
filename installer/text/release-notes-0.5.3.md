## Changes

- The modular kit switch is now **Send as modular kit** in the Unreal Engine section of the Export page, and the separate Modular kit card is gone. It is on by default for new projects and for projects that never set it, in the app and in `plynth link unreal set --kit`. A project that turned it off keeps it off. FBX and glTF exports are unchanged.
- The Unreal link files move to their Unreal 2.0 forms: job version 4, result version 2, link report version 2, kit layout version 2 and a new engine neutral assembly file. The export options file gets the send set, door, window and light class paths and the World Partition settings, and is written as version 6; older files read with the defaults and keep a copy in `backup`.
- Kit pieces now have ids that end in 12 hex digits instead of 6, because the kit folder in Unreal is shared by every building. Pieces sent by 0.5.2 are replaced by the upgrade of the 0.5.3 send.
