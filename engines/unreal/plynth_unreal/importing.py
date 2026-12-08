import unreal

from . import ue
from .errors import LinkError


# Returns the FBX import options Plynth uses: static meshes only, no materials or textures from the file,
# collision from the UCX_ meshes, the lightmap UV map from the file, normals from the file, scene converted to
# Unreal's axes and centimetres. With vertex_colours the file's vertex colours replace the mesh's, for the
# weathering the parents blend; otherwise the engine's own choice is left as it is.
def fbx_options(combine, collision, vertex_colours=False):
    options = unreal.FbxImportUI()
    ue.try_set(options, "automated_import_should_detect_type", False)
    ue.try_set(options, "import_mesh", True)
    ue.try_set(options, "import_as_skeletal", False)
    mesh_type = ue.enum_value("FBXImportType", "FBXIT_STATIC_MESH")
    if mesh_type is not None:
        ue.try_set(options, "mesh_type_to_import", mesh_type)
        ue.try_set(options, "original_import_type", mesh_type)
    ue.try_set(options, "import_materials", False)
    ue.try_set(options, "import_textures", False)
    ue.try_set(options, "import_animations", False)
    ue.try_set(options, "create_physics_asset", False)
    data = options.get_editor_property("static_mesh_import_data")
    ue.try_set(data, "combine_meshes", combine)
    # Interchange reads the UCX_ meshes only with this on. Both importers keep the UCX_ hulls when the file has
    # them and make a box only when it has none, so it stays off for files without collision meshes.
    ue.try_set(data, "auto_generate_collision", collision)
    ue.try_set(data, "one_convex_hull_per_ucx", True)
    ue.try_set(data, "generate_lightmap_u_vs", False)
    ue.try_set(data, "remove_degenerates", True)
    ue.try_set(data, "import_mesh_lo_ds", False)
    ue.try_set(data, "reorder_material_to_fbx_order", True)
    ue.try_set(data, "convert_scene", True)
    ue.try_set(data, "convert_scene_unit", True)
    ue.try_set(data, "force_front_x_axis", False)
    ue.try_set(data, "import_uniform_scale", 1.0)
    normals = ue.enum_value("FBXNormalImportMethod", "FBXNIM_IMPORT_NORMALS")
    if normals is not None:
        ue.try_set(data, "normal_import_method", normals)
    if vertex_colours:
        replace = ue.enum_value("VertexColorImportOption", "REPLACE")
        if replace is not None:
            ue.try_set(data, "vertex_color_import_option", replace)
    options.set_editor_property("static_mesh_import_data", data)
    return options


# The most files one import call takes, so a large send does not hold every source file in memory at once.
BATCH_FILES = 32


# Makes one import task of a file into a content folder, over the same asset paths when they exist.
def make_task(filename, folder, name, options=None, factory=None):
    task = unreal.AssetImportTask()
    task.set_editor_property("filename", filename)
    task.set_editor_property("destination_path", folder)
    task.set_editor_property("destination_name", name or "")
    task.set_editor_property("replace_existing", True)
    ue.try_set(task, "replace_existing_settings", True)
    task.set_editor_property("automated", True)
    task.set_editor_property("save", False)
    if options is not None:
        task.set_editor_property("options", options)
    if factory is not None:
        task.set_editor_property("factory", factory)
    return task


# Runs several import tasks in one call and returns, for each task, the package paths it made or updated.
def run_tasks(tasks):
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks(tasks)
    return [[ue.package_path(path) for path in (ue.try_get(task, "imported_object_paths", []) or [])] for task in tasks]


# Runs one import task into a content folder and returns the package paths it made or updated.
def run_task(filename, folder, name, options=None, factory=None):
    return run_tasks([make_task(filename, folder, name, options, factory)])[0]


# Splits a list into runs of at most BATCH_FILES items.
def batches(items):
    return [items[start:start + BATCH_FILES] for start in range(0, len(items), BATCH_FILES)]


# Returns True when the file holds UCX_ collision meshes.
def has_collision_meshes(filename):
    try:
        with open(filename, "rb") as handle:
            return b"UCX_" in handle.read()
    except OSError:
        return False


# Returns the names of the expected meshes that are missing, or have no collision when the file has some.
def missing_meshes(folder, names, need_collision):
    missing = []
    for name in names:
        mesh = ue.load(folder + "/" + name)
        if not isinstance(mesh, unreal.StaticMesh):
            missing.append(name)
        elif need_collision and ue.collision_count(mesh) <= 0:
            missing.append(name)
    return missing


# Deletes what an import made beside the expected assets (materials or textures it brought from the file),
# leaving anything that was there before it.
def drop_side_products(made, expected, existed_before):
    for path in made:
        if path not in expected and path not in existed_before:
            if not ue.delete(path):
                ue.warn("could not delete %s, which the import made beside the meshes" % path)


# Imports an FBX file into a folder, as one mesh named name or as one mesh per node when name is None, over
# the same asset paths when they exist. Lets the engine pick its importer first (Interchange when the project
# uses it for FBX), and imports again with the classic FBX importer when expected meshes or their collision
# are missing. Returns which importer worked.
def import_fbx(filename, folder, name, expected_names, vertex_colours=False):
    ue.make_folder(folder)
    expected = set(folder + "/" + item for item in expected_names)
    existed_before = set(ue.list_folder(folder, False))
    need_collision = has_collision_meshes(filename)
    combine = name is not None
    attempts = [("engine default", None)]
    if hasattr(unreal, "FbxFactory"):
        attempts.append(("classic FBX", unreal.FbxFactory))
    problems = []
    for label, factory_class in attempts:
        try:
            made = run_task(filename, folder, name, fbx_options(combine, need_collision, vertex_colours),
                            factory_class() if factory_class is not None else None)
        except Exception as error:
            problems.append("%s importer: %s" % (label, error))
            continue
        drop_side_products(made, expected, existed_before)
        missing = missing_meshes(folder, expected_names, need_collision)
        if not missing:
            ue.log("imported %s with the %s importer" % (filename, label))
            return label
        problems.append("%s importer left out or gave no collision to %s" % (label, ", ".join(missing[:5])))
        ue.warn(problems[-1])
    raise LinkError("import_failed", "Unreal Engine could not import %s: %s." % (filename, "; ".join(problems)))


# Imports several FBX files, each as import_fbx would, with the engine's own importer in one call for each batch.
# items are dicts with filename, folder, name, expected_names and vertex_colours. A batch call that fails, or a
# file whose meshes or collision are missing after it, is imported again on its own with import_fbx, which says so.
# Returns which importer worked for each item, in order.
def import_fbx_many(items):
    labels = []
    for batch in batches(list(items)):
        labels += import_fbx_batch(batch)
    return labels


# Imports one batch of FBX files in one call. See import_fbx_many.
def import_fbx_batch(items):
    if len(items) <= 1:
        return [import_fbx(item["filename"], item["folder"], item["name"], item["expected_names"],
                           item.get("vertex_colours", False)) for item in items]
    prepared = []
    for item in items:
        ue.make_folder(item["folder"])
        prepared.append({"expected": set(item["folder"] + "/" + name for name in item["expected_names"]),
                         "existed_before": set(ue.list_folder(item["folder"], False)),
                         "need_collision": has_collision_meshes(item["filename"])})
    try:
        tasks = [make_task(item["filename"], item["folder"], item["name"],
                           fbx_options(item["name"] is not None, ready["need_collision"], item.get("vertex_colours", False)))
                 for item, ready in zip(items, prepared)]
        made = run_tasks(tasks)
    except Exception as error:
        ue.warn("importing %d FBX files in one call did not work (%s), so each is imported on its own"
                % (len(items), error))
        return [import_fbx(item["filename"], item["folder"], item["name"], item["expected_names"],
                           item.get("vertex_colours", False)) for item in items]
    labels = []
    for item, ready, paths in zip(items, prepared, made):
        drop_side_products(paths, ready["expected"], ready["existed_before"])
        missing = missing_meshes(item["folder"], item["expected_names"], ready["need_collision"])
        if not missing:
            ue.log("imported %s with the engine default importer" % item["filename"])
            labels.append("engine default")
            continue
        ue.warn("the import of several files at once left out or gave no collision to %s, so %s is imported on its own"
                % (", ".join(missing[:5]), item["filename"]))
        labels.append(import_fbx(item["filename"], item["folder"], item["name"], item["expected_names"],
                                 item.get("vertex_colours", False)))
    return labels


# Imports one image as a texture asset over the same path when it exists, and returns the texture.
def import_texture(filename, folder, name):
    ue.make_folder(folder)
    path = folder + "/" + name
    existed_before = set(ue.list_folder(folder, False))
    # No factory is set, so the engine picks its texture importer, which handles every image format.
    made = run_task(filename, folder, name)
    drop_side_products(made, {path}, existed_before)
    texture = ue.load(path)
    if not isinstance(texture, unreal.Texture):
        raise LinkError("material_failed", "Unreal Engine could not import the texture %s." % filename)
    return texture


# Imports several images as texture assets of one folder, over the same paths when they exist, with one import call
# for each batch. files is a list of (filename, name). A batch call that fails, or a texture missing after it, is
# imported again on its own with import_texture, which says so. Returns the textures in order.
def import_textures(folder, files):
    out = []
    for batch in batches(list(files)):
        out += import_texture_batch(folder, batch)
    return out


# Imports one batch of images in one call. See import_textures.
def import_texture_batch(folder, files):
    if len(files) <= 1:
        return [import_texture(filename, folder, name) for filename, name in files]
    ue.make_folder(folder)
    existed_before = set(ue.list_folder(folder, False))
    expected = set(folder + "/" + name for _, name in files)
    try:
        made = run_tasks([make_task(filename, folder, name) for filename, name in files])
    except Exception as error:
        ue.warn("importing %d textures in one call did not work (%s), so each is imported on its own" % (len(files), error))
        return [import_texture(filename, folder, name) for filename, name in files]
    drop_side_products([path for paths in made for path in paths], expected, existed_before)
    out = []
    for filename, name in files:
        texture = ue.load(folder + "/" + name)
        if not isinstance(texture, unreal.Texture):
            ue.warn("%s was not there after the import of several textures at once, so it is imported on its own"
                    % filename)
            texture = import_texture(filename, folder, name)
        out.append(texture)
    return out
