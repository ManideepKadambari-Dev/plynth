import hashlib
import json
import os
import re
import shutil
import subprocess
import sys

PLUGIN_NAME = "PlynthLink"
MARKER = ".plynth_plugin_hash"
MODULE_FILE = "UnrealEditor-PlynthLink.dll"
NEEDED_PLUGINS = (PLUGIN_NAME, "PythonScriptPlugin")
SKIP_FOLDERS = ("Binaries", "Intermediate", "Saved", "Prebuilt")


# Returns the folder of the plugin sources that ships with Plynth, beside this package.
def plugin_source():
    return os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), PLUGIN_NAME)


# Returns the "major.minor" an engine version text starts with, for example 5.9 from 5.9.0. A plugin is built once for
# each minor version, because a build only loads in the engine version it was made for.
def minor_version(text):
    parts = str(text).split(".")
    if len(parts) < 2 or not parts[0].isdigit() or not parts[1].isdigit():
        raise ValueError("%r is not an engine version such as 5.9 or 5.9.0" % (text,))
    return "%s.%s" % (parts[0], parts[1])


# Returns the Prebuilt folder for an engine minor version when it holds the built module, else None. A folder without
# the module would make Unreal ask to rebuild the plugin, so it counts as no prebuilt plugin.
def prebuilt_folder(source, minor):
    folder = os.path.join(source, "Prebuilt", minor)
    return folder if os.path.isfile(os.path.join(folder, "Binaries", "Win64", MODULE_FILE)) else None


# Returns the files of the plugin sources, relative to its folder, in a fixed order.
def source_files(source):
    found = []
    for folder, folders, files in os.walk(source):
        folders[:] = sorted(name for name in folders if name not in SKIP_FOLDERS)
        for name in sorted(files):
            found.append(os.path.relpath(os.path.join(folder, name), source).replace("\\", "/"))
    return found


# Returns a fingerprint of the plugin sources, so a copy in a project is replaced only when Plynth ships another.
def source_hash(source):
    digest = hashlib.sha1()
    for relative in source_files(source):
        digest.update(relative.encode("utf-8"))
        with open(os.path.join(source, relative), "rb") as handle:
            digest.update(handle.read())
    return digest.hexdigest()


# Returns the project file inside a project folder, or the path itself when it is a project file.
def find_uproject(path):
    if os.path.isfile(path) and path.lower().endswith(".uproject"):
        return path
    if os.path.isdir(path):
        for name in sorted(os.listdir(path)):
            if name.lower().endswith(".uproject"):
                return os.path.join(path, name)
    raise FileNotFoundError("no .uproject file in %s" % path)


# Switches on in the project file every plugin the send needs: Plynth Link and Unreal's Python plugin it runs the steps
# with.
# Returns True when it changed the file.
def enable_in_project(uproject):
    with open(uproject, "r", encoding="utf-8") as handle:
        project = json.load(handle)
    plugins = project.setdefault("Plugins", [])
    changed = False
    for name in NEEDED_PLUGINS:
        entries = [entry for entry in plugins if entry.get("Name") == name]
        if any(entry.get("Enabled") is True for entry in entries):
            continue
        for entry in entries:
            entry["Enabled"] = True
        if not entries:
            plugins.append({"Name": name, "Enabled": True})
        changed = True
    if changed:
        with open(uproject, "w", encoding="utf-8", newline="\n") as handle:
            json.dump(project, handle, indent="\t")
            handle.write("\n")
    return changed


# Copies the plugin into <project>/Plugins/PlynthLink and enables it, unless the copy there is already this version.
# Prebuilt binaries for the project's engine minor version, when Plynth ships them in PlynthLink/Prebuilt/<minor>, go
# along; without them Unreal builds the module from the sources when it opens the project. Returns "installed" or
# "current".
def install(project, engine_version, source=None):
    source = source or plugin_source()
    uproject = find_uproject(project)
    target = os.path.join(os.path.dirname(uproject), "Plugins", PLUGIN_NAME)
    prebuilt = prebuilt_folder(source, minor_version(engine_version))
    wanted = source_hash(source) + (":prebuilt" if prebuilt else "")
    marker = os.path.join(target, MARKER)
    try:
        with open(marker, "r", encoding="utf-8") as handle:
            same = handle.read().strip() == wanted
    except OSError:
        same = False
    enabled = enable_in_project(uproject)
    if same:
        return "installed" if enabled else "current"
    if os.path.isdir(target):
        shutil.rmtree(target)
    for relative in source_files(source):
        destination = os.path.join(target, relative)
        os.makedirs(os.path.dirname(destination), exist_ok=True)
        shutil.copyfile(os.path.join(source, relative), destination)
    if prebuilt:
        shutil.copytree(prebuilt, target, dirs_exist_ok=True)
    with open(marker, "w", encoding="utf-8") as handle:
        handle.write(wanted + "\n")
    return "installed"


# Takes the folders of the PC that built a module out of the source file names the compiler leaves in its texts, so
# C:/Users/Someone/UE_5.9/Engine/Source/Array.h becomes Engine/Source/Array.h. Every text keeps its place and length in
# the file. Returns how many were changed.
def remove_local_paths(module, folders):
    with open(module, "rb") as handle:
        data = handle.read()
    count = 0
    for folder in folders:
        start = os.path.abspath(folder).replace("/", "\\").rstrip("\\").encode("mbcs" if os.name == "nt" else "utf-8") + b"\\"

        def shorter(found):
            text = found.group(0)
            return text[len(start):] + b"\0" * len(start)

        data, changed = re.subn(re.escape(start) + rb"[^\0]*", shorter, data, flags=re.IGNORECASE)
        count += changed
    if count:
        with open(module, "wb") as handle:
            handle.write(data)
    return count


# Builds the plugin for the engine in engine_folder with the engine's own build tool, into
# <source>/Prebuilt/<minor>. Run it once for each engine minor version the release supports.
def build(engine_folder, source=None):
    source = source or plugin_source()
    version_file = os.path.join(engine_folder, "Engine", "Build", "Build.version")
    with open(version_file, "r", encoding="utf-8") as handle:
        info = json.load(handle)
    minor = "%d.%d" % (info["MajorVersion"], info["MinorVersion"])
    package = os.path.join(source, "Prebuilt", minor + "_package")
    tool = os.path.join(engine_folder, "Engine", "Build", "BatchFiles", "RunUAT.bat" if os.name == "nt" else "RunUAT.sh")
    command = [tool, "BuildPlugin", "-Plugin=" + os.path.join(source, PLUGIN_NAME + ".uplugin"), "-Package=" + package,
               "-HostPlatforms=Win64", "-TargetPlatforms=Win64"]
    subprocess.run(command, check=True)
    final = os.path.join(source, "Prebuilt", minor)
    if os.path.isdir(final):
        shutil.rmtree(final)
    os.makedirs(final)
    shutil.copytree(os.path.join(package, "Binaries"), os.path.join(final, "Binaries"))
    module = os.path.join(final, "Binaries", "Win64", MODULE_FILE)
    remove_local_paths(module, [os.path.join(package, "HostProject", "Plugins", PLUGIN_NAME), engine_folder])
    shutil.rmtree(package)
    return final


# Runs from a command line: "install <project> <engine version>" or "build <engine folder>". The first line printed
# says what happened, the second the folder.
def main(args):
    if len(args) == 3 and args[0] == "install":
        print(install(args[1], args[2]))
        return 0
    if len(args) == 2 and args[0] == "build":
        print(build(args[1]))
        return 0
    print("usage: python -m plynth_unreal.plugin_install install <project> <engine version> | build <engine folder>")
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
