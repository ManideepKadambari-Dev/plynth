import os
import shutil
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
CHILD_ENV_NAME = "PLYNTH_TESTS_CHILD"
THREADS = "4"
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.dirname(HERE))


# Reads the option after the "--" in the command line: an optional file pattern, for example "test_probe*.py".
def pattern_from(argv):
    args = argv[argv.index("--") + 1:] if "--" in argv else []
    return args[0] if args else "test_*.py"


# Starts this same run again in a Blender that has its own user folders and a prepared extensions folder, and
# returns its exit code.
def run_with_private_extensions():
    import bpy
    from plynth import extensions
    root = tempfile.mkdtemp(prefix="plynth_ext_")
    try:
        env = extensions.environment(root)
        env[CHILD_ENV_NAME] = "1"
        try:
            extensions.prepare(os.path.join(root, "extensions"))
        except ValueError as error:
            print("%s The tests were not run." % error)
            return 1
        command = [bpy.app.binary_path, "--background", "--factory-startup", "-noaudio", "-t", THREADS,
                   "--offline-mode", "--python-exit-code", "3", "--python", os.path.abspath(__file__)]
        command += sys.argv[sys.argv.index("--"):] if "--" in sys.argv else []
        return subprocess.call(command, env=env, cwd=os.getcwd())
    finally:
        shutil.rmtree(root, ignore_errors=True)


# Makes TEMP the one temporary folder of the run. Python reads TMPDIR before TEMP, and a Git Bash shell sets
# TMPDIR, so without this a run from there would put temporary files elsewhere than a ctest run, and every
# child a test starts with its own TEMP would still follow the TMPDIR it inherited.
def use_temp_only():
    if os.environ.get("TEMP"):
        os.environ.pop("TMPDIR", None)
        tempfile.tempdir = None


# Runs the tests of this folder inside Blender and exits 1 when any fails.
def main():
    from plynth import extensions
    use_temp_only()
    if not extensions.is_private():
        if os.environ.get(CHILD_ENV_NAME):
            print("The prepared extensions folder is missing, so the tests were not run.")
            sys.exit(1)
        sys.stdout.flush()
        sys.exit(run_with_private_extensions())
    suite = unittest.defaultTestLoader.discover(HERE, pattern=pattern_from(sys.argv), top_level_dir=HERE)
    result = unittest.TextTestRunner(verbosity=2).run(suite)
    sys.stdout.flush()
    sys.exit(0 if result.wasSuccessful() else 1)


if __name__ == "__main__":
    main()
