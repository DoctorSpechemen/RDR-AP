# Building rdr1.apworld

An `.apworld` is a zip of the `rdr1` folder. From the `apworld` folder:

    python ../tools/build_apworld.py rdr1 rdr1.apworld

Use the script rather than zipping by hand: it adds the apworld container version (`version` / `compatible_version`) to the
built `archipelago.json`, which Archipelago needs to read the world version of an installed apworld. The source
`archipelago.json` must not contain them (Archipelago's own tests check that).

Tests: copy `rdr1` into an Archipelago source checkout's `worlds/` folder and run
`python -m pytest worlds/rdr1/test`.
