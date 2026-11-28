# App scenes

One file per app, named after its key: `<key>.c` defines `int sim_scene_<key>(void)`.
`build.py` finds it by name, and `clawpal_sim.exe <dir> <look> - app <key>` runs it.
`../sim_scene.h` lists what a scene can do; docs/ADDING-AN-APP.md has an example.
