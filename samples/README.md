# Samples

Everything here was drawn or written for Plynth, except the eleven scanned texture sets in `materials/`, which come from Poly Haven under CC0 1.0 (credits in `materials/README.md`). No plan image or model was downloaded.

| Folder | What it holds |
|---|---|
| `plans/` | Sample plan images and the walls, rooms and openings detection should find in them |
| `models/` | Small furniture and lamp models for the assets catalog |
| `materials/` | Texture sets for the materials catalog |
| `shapes/` | A custom opening outline |
| `decals/` | Twelve decals drawn for Plynth (stains, cracks, leaks and dirt), each a folder with a colour map, an opacity map and a `material.json`, and `make_decals.py` that draws them |
| `styles/` | Three style presets, `modern`, `cottage` and `industrial`, each one file that changes the materials, trim, roof type, railing style and window frames of a whole house |
| `styles/interiors/` | Four interior styles, `luxury`, `plain`, `poor` and `shack`, each one file that sets the floor, wall and ceiling materials, false ceiling, ceiling fixtures and trim inside, and for the shack boarded windows, weathering and rubble |
| `generators/` | Generator scripts for the build |
| `projects/` | Four finished sample projects, `apartment`, `house`, `modern-villa` and `lamp-lab` |
| `tools/` | The scripts that draw the plans and build the sample projects |

`samples.json` lists the sample models, materials and projects, so the app and `plynth samples` can find them.

## Sample projects

Each folder in `projects/` is a complete project: `project.json`, `plan.json`, `export-options.json` and the plan image in `plans/`. The lamp lab also has `lamps.json`, what its checks expect of each lamp. They all use the sample models and materials, so add those to your library first (Catalog > Add the sample items, or `plynth samples add`).

| Project | What it holds |
|---|---|
| `apartment` | One floor with five rooms (two bedrooms, a bathroom, a kitchen and a living room), 16 walls, 9 doors and windows, 15 furniture items, 5 lights, and materials on every surface |
| `house` | Two floors of four rooms each, with 12 openings on each floor, a stair between them, 17 furniture items, lights, a gable roof and a flat roof over the one storey strip |
| `modern-villa` | Two floors, about 14 by 9 m: an open living room with a glass wall onto a timber deck, an upper floor that hangs 1.5 m over the deck, a balcony, a green roof strip, an entrance canopy, slat screens, stone and timber cladding, light strips and a landscaped site with a boundary wall and gate |
| `lamp-lab` | Two rooms with eleven lamps of different kinds: pendants, a three bulb pendant, a ceiling tube, a strip, a downlight, wall sconces, a wall spot, a floor lamp and a table lamp. Two are stored the wrong way round in their files, so the import has to turn them. Before you build it, give each lamp its bulb with `plynth assets light <id> --bulb-slot Bulb` |

To open a copy you can change, use either way:

- In the app, go to the home screen and click a project under **Sample projects**.
- On the command line, run `plynth samples open <id> --to <folder>`, for example `plynth samples open apartment --to D:\Work`.

The samples folder itself is never changed.

`tools/make_sample_projects.py` rebuilds both projects from the sample plans using `plynth` commands: scale, detection, room types, furniture, materials, a door from the catalog, lights, and for the house the upper floor, the stair and the roofs. It needs Blender, because it adds the sample items to a scratch library first. Run it with the program and an empty scratch folder:

```
python samples/tools/make_sample_projects.py --plynth <plynth.com> --scratch <empty folder>
```

It copies only the project files into `projects/` and updates `samples.json`. Run it in a shell whose `PLYNTH_CONFIG_DIR` keeps it away from your own settings. Add `--library <folder>` to use a library that already holds the sample items.

`tools/make_lamp_lab.py` writes the lamp lab and its `lamps.json` from the lamp models. It needs only the Python standard library:

```
python samples/tools/make_lamp_lab.py
```

## License

These files are dedicated to the public domain under CC0 1.0 Universal. The full text is in `LICENSE` in this folder:

- the plan images and their expected files in `plans/`
- the models, their material files and pictures in `models/`
- the textures and `material.json` files in `materials/` (eleven sets by Poly Haven authors, published as CC0)
- the shape files in `shapes/`
- the decal pictures and `material.json` files in `decals/`
- the sample projects in `projects/`
- `samples.json`

These files are code under GPL-3.0-or-later, like the rest of Plynth (see `LICENSE` at the top of the repository):

- the generators in `generators/`
- the script `decals/make_decals.py`
- the scripts `tools/make_sample_plans.py`, `tools/make_sample_projects.py`, `tools/make_lamp_lab.py`, `models/make_sample_models.py` and `materials/make_sample_materials.py`

The README files are documentation. Plynth's logo and program icon are not part of the samples and are not CC0.
