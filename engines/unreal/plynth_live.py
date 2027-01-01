import glob
import os
import sys


# Returns the time the newest file of the package was written, which tells an updated Plynth from the loaded one.
def package_stamp(folder):
    return max([os.path.getmtime(name) for name in glob.glob(os.path.join(folder, "plynth_unreal", "*.py"))] or [0.0])


# Runs one live change: the message file is the first argument after the script. The package stays loaded between
# changes, so only the first one after a start or an update takes time to load it.
def main():
    folder = os.path.dirname(os.path.abspath(globals().get("__file__") or sys.argv[0]))
    if folder not in sys.path:
        sys.path.insert(0, folder)
    stamp = (folder, package_stamp(folder))
    live = sys.modules.get("plynth_unreal.live")
    if live is None or getattr(live, "LOADED_STAMP", None) != stamp:
        for name in list(sys.modules):
            if name == "plynth_unreal" or name.startswith("plynth_unreal."):
                del sys.modules[name]
        from plynth_unreal import live
    live.LOADED_STAMP = stamp
    return live.run_file(sys.argv[1])


main()
