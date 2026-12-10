## Changes

- Texture atlas for small parts and props: `plynth export --atlas` puts the pictures of small fittings and props on shared pages, so a building needs fewer materials and draw calls. No picture is made smaller: a page grows, or the pictures go on more pages. The originals stay for editing.
- Trim sheets: `plynth export --trim-sheets` puts the pictures of skirtings, sills, casings, cornices, railings and guards on shared sheets, each cut to the rows it uses and kept at full resolution, so a handful of textures covers every trim.
- Wear from the real shape of the building: `plynth export --bake-wear` writes a vertex colour layer, Plynth_Shape, with occlusion (corners, under sills, behind frames) in red, edges in green and thickness in blue, so engine materials put dirt in real corners and wear on real edges. A quality target can turn each of the three on.
