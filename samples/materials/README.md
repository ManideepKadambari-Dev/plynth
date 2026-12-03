# Sample materials

Fourteen materials. Eleven are 2K scanned sets from Poly Haven, which publishes them under CC0 1.0. Three are drawn
for Plynth by `make_sample_materials.py` (`white_paint`, `brushed_steel` and `clear_glass`). Each folder is a
texture set with a `material.json` that gives its id, name, groups, tags, class (what it is made of), license
(`cc0`) and tile size.

Each scanned set holds a base color and an OpenGL normal map (JPG), and roughness, ambient occlusion and height maps
(grey JPG), all 2048 x 2048. The height map is not used by the build yet. It is kept and listed in `material.json` so a material can use it later.
The tile size is the real size of the scanned area, as Poly Haven gives it.

| Id | Tile size (m) | Maps | Poly Haven set | Author |
|---|---|---|---|---|
| `white_paint` | 1.0 x 1.0 | base color, normal, roughness, occlusion, height | drawn | |
| `brushed_steel` | 0.5 x 0.5 | base color, normal, roughness, metallic, occlusion, height | drawn | |
| `clear_glass` | 1.0 x 1.0 | values only: color, roughness 0.05, opacity 0.2 | drawn | |
| `red_brick` | 1.4 x 1.4 | base color, normal, roughness, occlusion, height | [Red Brick](https://polyhaven.com/a/red_brick) | Rob Tuytel |
| `oak_planks` | 1.2 x 1.2 | same | [Oak Wood Planks](https://polyhaven.com/a/oak_wood_planks) | Dimitrios Savva |
| `grey_tile` | 3.0 x 3.0 | same | [Large Floor Tiles 02](https://polyhaven.com/a/large_floor_tiles_02) | Rob Tuytel |
| `painted_wood` | 1.8 x 1.8 | same (white painted boards) | [White Planks Clean](https://polyhaven.com/a/white_planks_clean) | Rob Tuytel |
| `roof_tiles` | 2.0 x 2.0 | same | [Roof Tiles](https://polyhaven.com/a/roof_tiles) | Stephan Seeliger |
| `concrete` | 1.5 x 1.5 | same (smooth grey concrete render) | [Plaster Grey 04](https://polyhaven.com/a/plaster_grey_04) | Rob Tuytel |
| `light_render` | 1.0 x 1.0 | same (warm light grey render, darker than `white_paint`) | [White Plaster 02](https://polyhaven.com/a/white_plaster_02) | Rob Tuytel |
| `stone_cladding` | 2.06 x 2.06 | same (grey stone blocks) | [Stone Wall 05](https://polyhaven.com/a/stone_wall_05) | Charlotte Baglioni |
| `timber_cladding` | 1.0 x 1.0 | same (dark horizontal boards, also for slat screens) | [Wood Plank Wall](https://polyhaven.com/a/wood_plank_wall) | Dimitrios Savva |
| `wood_soffit` | 2.0 x 2.0 | same (light boards for the underside of overhangs) | [Wooden Planks](https://polyhaven.com/a/wooden_planks) | Dario Barresi (processing), Charlotte Baglioni (photography) |
| `grass` | 2.0 x 2.0 | same | [Leafy Grass](https://polyhaven.com/a/leafy_grass) | Charlotte Baglioni |

The scanned images were converted from Poly Haven's 2K files to JPG (quality 88 for color and normal, 85 for the grey maps) to keep the folder small. Nothing else was changed.

The two drawn sets are 512 x 512 and have every map that applies; clear glass has only values, since a normal or height map means nothing for it. The three drawn materials use different file names (`paint.png`, `brushed_steel_basecolor.png`) so the name matching of the importer is still exercised. The scanned sets list their maps in `material.json`.

Blender must not use your own settings folders for these commands. Set all five user variables to a folder you can throw away first (PowerShell):

    $p = "$env:TEMP\plynth-blender-private"
    foreach ($d in "", "config", "scripts", "extensions", "datafiles") { New-Item -ItemType Directory -Force "$p\$d" | Out-Null }
    $env:BLENDER_USER_RESOURCES = $p
    $env:BLENDER_USER_CONFIG = "$p\config"
    $env:BLENDER_USER_SCRIPTS = "$p\scripts"
    $env:BLENDER_USER_EXTENSIONS = "$p\extensions"
    $env:BLENDER_USER_DATAFILES = "$p\datafiles"

To draw the three drawn materials again:

    blender --background --factory-startup --python samples/materials/make_sample_materials.py

To draw only some of those, name them after `--`:

    blender --background --factory-startup --python samples/materials/make_sample_materials.py -- white_paint

To use them, import the folders into the materials catalog (the app's "Add the sample materials", or
`plynth materials import samples\materials\*`).

## License

The textures and `material.json` files are CC0 1.0 (see `samples/LICENSE`): the drawn ones were dedicated for Plynth, and the scanned ones are published under CC0 by their authors at Poly Haven (https://polyhaven.com/license). `make_sample_materials.py` is code under GPL-3.0-or-later.
