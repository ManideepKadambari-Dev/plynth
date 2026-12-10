import os
import unittest

import bpy
from mathutils import Vector

import helpers
import test_export_from_core as base
import test_export_hidden_faces_look as look

OUTSIDE_VIEWS = ("out_sw", "out_se", "out_ne", "out_nw", "low_south", "low_west")
OUTPUT_ENV = look.OUTPUT_ENV
CHANGED_LIMIT = 0.03


# Returns the views of one building that look at it from outside only.
def outside_only(views):
    return [view for view in views if view[0] in OUTSIDE_VIEWS]


class InteriorSplitLookTests(helpers.TempFolderTest):
    # Returns the export job of the scratch house with the shaping keys given, written into its own folder.
    def job(self, name, house, **shaping):
        project, library = base.shared_house() if house else base.shared_project()
        raw = "from_core_house_export" if house else "from_core_export"
        job = base.fill(base.load_job(raw), project, library)
        job["params"]["profile"] = "plain"
        job["params"]["write"] = True
        job["params"]["force"] = False
        job["params"]["output_folder"] = self.path(name, ".staging")
        job["params"]["shaping"].update(shaping)
        job["result_file"] = self.path(name, "result.json")
        os.makedirs(self.path(name), exist_ok=True)
        return job

    # Runs an export and returns its output.
    def run_job(self, job):
        result = self.run_task("export", job["params"], job_id="export-1")
        self.assertTrue(result["ok"], result["error"])
        self.assertTrue(result["output"]["written"], result["output"]["checks"])
        return result["output"]

    # Renders the outside views of a file into the folder. Returns the pictures by view name.
    def render(self, path, folder, prefix):
        pictures, _ = look.render_file(path, folder, prefix)
        return {name: picture for name, picture in pictures.items() if name in OUTSIDE_VIEWS}

    # Compares two sets of pictures; returns the worst share of pixels that show a colour the other does not have near
    # the same place.
    def worst_share(self, first, second, label):
        worst = 0.0
        for name, picture in first.items():
            flips, strays, changed = look.compare_pictures(picture, second[name])
            share = changed / float(picture.shape[0] * picture.shape[1])
            print("%s view %-10s edge flips: %d, strays: %d, new colours: %d (%.3f%%)"
                  % (label, name, flips, strays, changed, share * 100.0))
            worst = max(worst, share)
        return worst

    # The building with its inside apart, written as it is for the plain profile, looks the same from outside as the
    # whole building, and the outside only version looks the same from outside but for what shows through windows.
    def compare(self, house, file_name, prefix):
        whole = self.job("whole", house)
        split = self.job("split", house, split_interior=True)
        outer = self.job("outer", house, exterior_only=True)
        self.run_job(whole)
        self.run_job(split)
        output = self.run_job(outer)
        folder = os.environ.get(OUTPUT_ENV) or self.path("pictures")
        os.makedirs(folder, exist_ok=True)
        whole_pictures = self.render(self.path("whole", ".staging", file_name), folder, prefix + "_whole")
        split_pictures = self.render(self.path("split", ".staging", file_name), folder, prefix + "_split")
        exterior_pictures = self.render(self.path("outer", ".staging", output["exterior"]["file"]), folder,
                                        prefix + "_exterior")
        # The split building is the same pixel for pixel but for edges.
        self.assertLess(self.worst_share(whole_pictures, split_pictures, prefix + " split"), 0.0001)
        # The outside only version differs only behind windows and doors.
        self.assertLess(self.worst_share(whole_pictures, exterior_pictures, prefix + " exterior"), CHANGED_LIMIT)
        print("%s exterior: %d triangles, %d back planes" % (prefix, output["exterior"]["triangles"],
                                                              output["exterior"]["back_planes"]))

    # The furnished house.
    def test_house_with_furniture(self):
        self.compare(False, "m9.fbx", "m9")

    # The two floor house with its stair and roofs.
    def test_two_floor_house(self):
        project, _ = base.shared_house()
        job = self.job("probe", True)
        name = job["params"]["groups"][0]["file"]
        self.compare(True, name, "house")


if __name__ == "__main__":
    unittest.main()
