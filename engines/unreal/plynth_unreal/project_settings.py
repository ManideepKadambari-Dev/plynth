import os

import unreal

from . import ue

RENDERER_SECTION = "[/Script/Engine.RendererSettings]"
WINDOWS_SECTION = "[/Script/WindowsTargetPlatform.WindowsTargetSettings]"
SM6 = "PCD3D_SM6"


# Returns the text of the project's Config/DefaultEngine.ini, or None when it cannot be read.
def engine_ini():
    try:
        path = os.path.join(ue.project_folder_on_disk(), "Config", "DefaultEngine.ini")
        with open(path, "r", encoding="utf-8-sig", errors="replace") as handle:
            return handle.read()
    except Exception:
        return None


# Returns the lines of one section of an ini text, without the section line, stripped.
def section_lines(text, section):
    found = []
    inside = False
    for line in (text or "").splitlines():
        line = line.strip()
        if line.startswith("["):
            inside = line == section
            continue
        if inside and line and not line.startswith(";"):
            found.append(line)
    return found


# Says from an ini text whether the project allows baked lighting: False for r.AllowStaticLighting set to False or 0,
# True for True or 1, None when the text does not say.
def static_lighting_in(text):
    for line in section_lines(text, RENDERER_SECTION):
        key, _, value = line.partition("=")
        if key.strip() == "r.AllowStaticLighting":
            return value.strip().lower() not in ("false", "0")
    return None


# Says from an ini text whether the project's Windows shaders include shader model 6, which Nanite needs: True when a
# D3D12 shader format line adds PCD3D_SM6, False when the text has none (the engine's default is SM5 alone).
def shader_model_6_in(text):
    for line in section_lines(text, WINDOWS_SECTION):
        key, _, value = line.partition("=")
        if key.strip().lstrip("+") == "D3D12TargetedShaderFormats" and not key.strip().startswith("-") and \
                value.strip() == SM6:
            return True
    return False


# Returns True when the project allows baked lighting: as its DefaultEngine.ini says, which Project Settings writes,
# else as the editor's rendering settings say, else allowed, as in the engine's own default.
def static_lighting_allowed():
    found = static_lighting_in(engine_ini())
    if found is not None:
        return found
    try:
        settings = unreal.get_default_object(unreal.RendererSettings)
        return bool(settings.get_editor_property("allow_static_lighting"))
    except Exception:
        return True


# Returns True when the project's shaders include shader model 6, False when they do not, so the editor draws the
# fallback mesh of every Nanite mesh instead, or None when the project's settings cannot be read.
def draws_nanite():
    text = engine_ini()
    return None if text is None else shader_model_6_in(text)
