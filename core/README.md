# TemenCAD core

The modelling runtime as one C library: the [lamassu-js](https://github.com/mdy-docs/lamassu-js)
JavaScript engine runs the user's script, [Manifold](https://github.com/elalish/manifold) does the
geometry through its C binding, and a JavaScript prelude in between defines the TemenCAD API.
The same library links into the browser (Emscripten), a native command line tool, and later a
Swift package. Nothing in `src/` depends on the host platform.

```
 user script (main.js + imports)        JavaScript, lamassu subset
 ───────────────────────────────
 src/prelude.js                          JavaScript, lamassu subset: Shape, box(), union(), echo()…
 ───────────────────────────────
 src/natives.c   the __cad namespace     C: flat natives over manifoldc, shapes as numeric handles
 src/host.c      engine + modules + run  C: one VM, a module loader over the project files, the run loop
 src/archive.c   .temen archives         C: zip read / write in memory, the web app's project rules
 src/export.c    STL and 3MF             C: the web app's src/export.js, byte for byte
 src/pick.c      pointing and measuring  C: the web app's src/pick-geometry.js, word for word
 src/render.c    the render sheet        C: the web app's src/render.js, pixel for pixel
 src/conversation.c  the chat in a .temen    C: format 2 (CONVERSATION.md), over json.c and codec.c (SHA-256, base64)
 ───────────────────────────────
 lamassu-js (third_party)   manifold + Clipper2 (third_party)   miniz (core/third_party)
```

`.temen` projects are plain zips. `temen_archive_read` / `temen_archive_write` read and write them in
memory with the vendored miniz 3.1.2 (MIT, compiled without stdio and without zlib names, so it cannot
clash with a system zlib); `temen_project_read` applies the rules of the web app's `Project.fromZip`
(`src/project.js`: paths normalized, folders, `__MACOSX/` and dotfiles dropped, a lone script becomes
`main.js`, `.assistant/` kept apart as extras) and must stay in step with it. None of this needs a
`TemenCore`. The browser keeps using fflate, so the WebAssembly build does not link it. The native
`temencore` tool builds a `.temen` directly; `core/test/project.temen` and `lone.temen` are fixtures
written by fflate, built by `core/test/run-native.sh` and read by the Swift tests.

`temen_write_stl` and `temen_write_3mf` (`src/export.c`) write parts as the web app's `src/export.js`
does, byte for byte (3MF compared file by file inside the zip, since the two zip writers differ): the
same Z-up coordinates, normals rounded as V8's `Math.hypot` gives them, and numbers formatted as
`toFixed(5)` rounds ties, away from zero. `npm run core:export` (`core/test/export-parity.mjs`) checks
it on every test script, the demo and a `.temen` against the JavaScript command line; keep the two
files in step. The native `temencore -o out.3mf` uses them.

`temen_pick_*` (`src/pick.c`) is what the user tapped on a part's mesh: the whole flat face, or the
hole, boss, fillet or sphere it belongs to (welded topology, coplanar facets, then a smooth region fitted
with a cylinder or sphere), with a short label for a chip and a sentence for the assistant; and the
measurement between two tapped points. It ports `src/pick-geometry.js` operation for operation, down to
summation order, V8's `Math.hypot` and `Math.atan2` (lamassu's fdlibm kernel), so the words match:
`npm run core:pick` (`core/test/pick-parity.mjs`) compares about 60 picks and measurements per part on
every test script and the demo against the JavaScript module (13,429 at the time of writing). The web
app still uses the JavaScript module; keep the two in step.

`temen_render_views` (`src/render.c`) draws the render sheet: labelled views (titles with the size,
part names, scale bar, axes), ghosts translucent, section cuts with red cut faces, the script's
dimensions and marks, as PNG through miniz. It ports `src/render.js` with its float32 colour and depth
buffers, V8's `Math.hypot`, `Math.round` and `toFixed`, lamassu's fdlibm `sin` / `cos`, and the same text
outlines, so `npm run core:render` (`core/test/render-parity.mjs`) finds every pixel identical on every
test script, the demo, sections and unlabelled renders. The native `temencore --png` uses it (`--views`,
`--size`, `--section`, `--no-labels`, as the JavaScript command line takes them).

`temen_conversation_pack` / `temen_conversation_unpack` (`src/conversation.c`) are the assistant
conversation inside a `.temen`, format 2, specified in `CONVERSATION.md`: `.assistant/conversation.json`
and content-addressed `.assistant/blobs/<sha256>`. Packing moves inline base64 sources into blobs and
rewrites references to the app's own blobs to their SHA-256; unpacking checks the format and every
blob's hash and restores the base64 inline. One implementation for every app: the web app calls it in
its worker (`packConversation` / `unpackConversation` in `wasm/index.js`), the iPhone app through
`TemenConversation` in the Swift package. `src/json.c` is a JSON tree that round-trips (key order and
number text kept). `core/test/conversation-test.c` tests it on its own (run by `run-native.sh`, and
under the sanitizers with `cc -fsanitize=address,undefined`); the WebAssembly smoke test and the Swift
tests check the bindings.

Same mesh everywhere: Manifold evaluates booleans lazily, and when it flattens a chain such as
`(a - b) - c` into `a - (b + c)` it only collapses a node nothing else holds (`shared_ptr` use
counts), so shared work is done once. A JS shape holds its node until the collector frees it, so
shapes that were unreachable but not yet collected counted as holders, and the triangulation (never
the volume) followed the collector's timing: what the script allocated before, and 32- against 64-bit
heaps, so the browser and the native core meshed the same script differently. Shapes now carry a
`lazy` flag (booleans, and transforms of lazy shapes), and `temen_settle` in `src/natives.c`
collects garbage once before anything evaluates lazy shapes, then evaluates them in the same native
call, so Manifold sees exactly the shapes the script can still reach. A query on a lazy shape costs
one collection: unmeasurable on the test scripts and the demo, about +5% for a bounds query after
every boolean with 40,000 live JS objects. Ignoring the use counts in Manifold instead was
deterministic too, but recomputes genuinely shared work (20× slower when every intermediate of a
loop is kept and evaluated newest first). `core:test` (4s) and `core:export` check it.

## Why a prelude in JavaScript rather than a full C port

The earlier plan was to port `src/cad.js` and friends to C. With lamassu the argument for that
mostly disappears: lamassu runs everywhere the C core runs, so a JavaScript prelude is just as
portable, and it keeps argument checking, defaults, overloads and formatting in the language
they were written in. Only the geometry crosses into C, as Manifold handles. The parts of the
app that work on meshes directly (fillets, printability checks, heightmaps) can still move into
C one at a time when the interpreter is too slow for them; the boundary is a flat function
table, so that is a local change.

The prelude must follow the same JavaScript subset scripts do (no classes, getters, `instanceof`,
typed arrays), which is why `Shape` is a constructor function with prototype methods.

## Build

Submodules first: `git submodule update --init --recursive`. Manifold fetches Clipper2 with
CMake's FetchContent, so the first configure needs network.

```sh
npm run core:native     # cmake -S core -B build/native && cmake --build build/native
build/native/temencore model.js -o model.stl
build/native/temencore project-dir/

npm run core:wasm       # emcmake cmake -S core -B build/wasm && cmake --build build/wasm  (needs emsdk on PATH)
npm run core:test       # node core/test/smoke.mjs — exact volumes through the wasm build
npm run core:diff       # node core/test/diff.mjs — every test script, old runner vs core
```

The wasm build lands in `core/wasm/dist/` (ignored by git); `core/wasm/index.js` wraps it with
`createRuntime()` → `run(files)` returning `{ ok, error, messages, parts, ms }`, the same shape the
browser worker produces today so the app can swap runtimes.

## What works

Primitives (`box`/`cube`, `sphere`, `cylinder`, `cone`, `roundedBox`, `torus`, `polygon`, `prism`),
booleans (`union`, `difference`, `intersect`, `hull` including hulls of raw points), transforms,
`resize`, `bounds`/`align`/`onPlate`, arrays (`linearArray`, `polarArray`, `grid`), naming, colours,
ghost/hidden, `echo`/`log`/`assert`/`show`, multi-file projects with relative imports, font imports
as names, return of a shape, an array or a named object, mesh extraction, binary STL from the CLI.

The 2D layer: `Sketch` with translate/rotate/scale/resize/mirror, 2D booleans and hull, `offset`,
`fillet`, `chamfer`, `bounds`, `area`, `toPolygons`; `circle`, `ellipse`, `rect`/`square`,
`roundedRect`, `regularPolygon`, `polygon2d` with holes, `slot`, `teardrop`, `bridgedCircle`; the
pen (`sketch().moveTo/lineTo/line/horizontal/vertical/arcTo/tangentArcTo/fillet/close`); `extrude`
(centre, twist, scale, slices), `revolve`, `projection` (footprint or a cut). Booleans and `hull`
dispatch to 2D when every argument is a sketch, as in the app.

Screws and holes: `SCREWS`, `screw`, `screwHole` (clearance, tap, counterbore, countersunk, `bridge`),
`nutPocket`, `heatInsert`, `hole` (teardrop, bridge, round; any axis). The printer profile: `printer`,
`printProfile`, `wall`, `layers`, `fit`, `peg`, `FITS`; a declared profile compensates `hole()` and is
returned to the host (`temen_profile`, `result.profile`).

Placement and measurement: `s.face()`, `Face.point`, `placeOn`, `at()` on faces and anchors,
`alignTo`, anchors that travel through transforms and booleans (`s.anchor(name, point, normal)`,
`s.anchor(name)`, `s.anchors`), `distance`, `rectPattern`, `gridPattern`, `intersects`,
`interference`, `overlap`, `clearance` (Manifold's min-gap), and the annotations `dimension` and
`mark`, delivered to the host as JSON records (`temen_annotation`, `result.annotations`).

Paths and sweeps: `Path` with transforms, `smooth`, `append`, `length`, `pointAt`, `tangentAt`;
`path`, `line`, `arc`, `helix`, `bezier`; `sweep` with minimal or upright frames, twist, scale and a
varying profile (and the tight-bend warning); `polyhedron` and `loft`, all through one native that
builds a solid from raw triangles plus Manifold's polygon triangulation for caps.

Edge fillets and chamfers: `fillet`, `chamfer`, `sharpEdges`, the edge selectors ('all', 'top',
'bottom', 'horizontal', 'vertical', 'convex', 'concave', lists, functions), concave-then-convex
passes with mitred chains; the mesh is read through the `mesh` native and the edge walk stays in the
prelude (test/fillet.js builds in 117 ms against 83 ms on V8).

Text: `text`, `text3d`, `emboss`, `engrave` on faces and anchors. Glyph outlines come from
stb_truetype in `src/text.c` (TrueType and CFF, cmap, advances, GPOS/kern kerning), laid out like
opentype.js (advance, kerning, letterSpacing * size, alignment) and flattened with `curveSegments`
points per curve. The five bundled fonts are embedded at build time; a project's `.ttf`/`.otf`
files are registered for the run and named by their path, as in the app. Not covered: GSUB
ligatures, which opentype.js applies to Latin text by default, so "fi" stays two glyphs here.

Images and mesh imports: `import photo from './photo.png'` (PNG, JPEG and the other formats
stb_image reads, in `src/image.c`) gives a `GrayImage` with `at`, `sample`, `invert`, `gamma`,
`normalize`, `blur`, `crop`, `resize`, `flip`; `heightmap` and `lithophane` build reliefs from an
image or a function; `import part from './part.stl'` reads binary or ASCII STL, welded and turned
Y-up. PNG decoding is exact, so reliefs match the app; JPEG decoders round differently, so JPEG
brightness can differ by a few 1/255. Resize, blur and the relief mesh run natively; test/images builds in
0.45 s against 1.0 s on V8.

Printability: `overhangs`, `unsupported` (islands and bridges by casting rays downward),
`minWallThickness` (rays cast inward from an area-weighted sample of faces), `printability` with
its verdict and problem list, and the first-layer rule; all over the `mesh` native in the prelude.

Minkowski and shells: `minkowski`, `s.round`, `s.erode` (exact plane trimming for convex solids,
a Minkowski difference otherwise), `shell` with open sides, and `roof`, built Y-up with the same
batching of cone cutters as the app.

Each run gets a fresh engine context; Manifold objects are released in bulk after the run, as
the browser app does with `releaseAll()`.

Every script under `test/` and the demo script build identically on both runtimes
(`npm run core:diff`: 12 ok, 0 differ, 0 unsupported). The per-triangle and per-pixel loops that
were slow on the interpreter now run natively with the same arithmetic: `solidFromTriangles`
(consistent orientation, build, volume-sign flip, used by sweep, loft, fillet, polyhedron, STL
import), `heightmapSolid`, `minWall`, `imageResize` and `imageBlur`. Timings against V8 today:
images 0.45 s vs 1.0 s, print 0.11 s vs 0.09 s, sweep 0.19 s vs 0.24 s, the demo 0.23 s vs 0.25 s;
the rest within a few tens of milliseconds. The JavaScript they replaced lives on in the app's
`src/mesh.js`, `src/image.js` and `src/print.js` until the app swap retires them.

Note on fonts: the vendored `stb_truetype.h` is patched to keep vertex coordinates as floats, so
the implied on-curve point between two off-curve points is the exact midpoint. The stock header
halves it with an integer shift, which moved TrueType outlines by half a font unit against
opentype.js. With the patch, text outlines agree with the app to the last digit. `npm run core:diff` says which test scripts the
core already builds identically.

## In the app

`src/core-runner.js` wraps `core/wasm/index.js` behind the `runScript` contract the app always used;
the worker (`src/worker.js`) and the command line (`src/headless.js`) build on it, and nothing else.
The JavaScript modelling layer that preceded the core (`runner.js`, `cad.js` and friends, the
`manifold-3d` and `opentype.js` packages) is gone: `src/render.js` draws its labels with
`temen_text_outlines` and cuts sections with `temen_cut_mesh`, both part of the C API, and the
CLI's `--check` runs `src/mesh-check.js` over the built buffers. CI installs the Emscripten SDK and
runs `npm run core:wasm` before the tests and the site build.

## Limits: memory and time

A build has one memory limit for the script engine's heap and Manifold's meshes together
(`temen_set_memory_limit`; 1.5 GB in the wasm build, none natively unless the host sets one).
`src/guard.cpp` holds it: Manifold's mesh buffers are allocated through the core
(`src/manifold_alloc.h`, force-included into Manifold's sources) and counted, and the engine's
own heap limit is kept at what the geometry leaves (`js_vm_set_heap_limit`). An allocation the
limit or the system refuses throws `std::bad_alloc` inside Manifold; every `__cad` native runs
through `temen_guarded_native`, which catches it before it reaches the engine and ends the run
with "The model needs more memory than a build may use". This also closes a crash: Manifold's
release build does not check `malloc`, so running out of memory wrote through a null pointer
(silent corruption under wasm, where address 0 is ordinary memory).

`temen_interrupt` (any thread) stops a run: the script at its next instruction, a boolean being
evaluated between its sub-booleans (Manifold's `ExecutionContext`, attached as shapes settle).
The run fails with "The build was stopped" at the line it reached, and the jobs it left queued
are dropped (`js_discard_jobs`). Hosts keep the time limit: the native `temencore` tool and the
Swift package with a timer (`--timeout`, `build(files:timeLimit:)`), the browser by ending its
worker (Cancel), the Node command line by ending a worker thread (`--timeout`, default 300 s).

Known: Manifold caches the partitions it refines spheres with, process-wide and without a bound
(`subdivision.cpp`); a sphere with tens of thousands of segments leaves its partitions held,
counted against later builds' limit.

## Regression test

`core/test/diff.mjs` builds every script under `test/` and the demo script on the core and compares
part names, volumes, bounds, colours, flags, annotations and the printer profile with
`core/test/golden.json`: what the JavaScript modelling layer produced, recorded when the two
runtimes built every script identically, just before that layer was retired. `DIFF` means the core
has moved from that reference.

## lamassu

The core builds against `lamassu.h` alone. Every change TemenCAD needed from lamassu is in; where
lamassu still differs from V8 (left-out builtins, design decisions, known quirks) is listed in
lamassu's [deviations page](../third_party/lamassu-js/docs-site/guide/deviations.md). A new gap
found while building the core goes there, with the fix that seems right; none is worked around here.

Language gaps that scripts hit are documented in `api.html` (Script language) and the skill:
getters/setters in object literals. Object keys enumerate in the
language's order (array-index names ascending, then insertion order), so parts from
`return { body, lid }` come out as body, lid in every runtime.

## Swift and native use

`include/temencad.h` is plain C with no Emscripten or POSIX dependence beyond `clock_gettime`.
`core/swift/` is the Swift package: `build-xcframework.sh` builds the core, lamassu, Manifold and
Clipper2 with CMake for macOS (arm64 + x86_64), iOS and the iOS simulator and merges them into
`TemenCore.xcframework`; the `TemenCAD` target wraps the C API (`TemenCore().build(files:)` →
parts as float and index buffers, messages with script lines, annotations, the printer profile;
`memoryLimit`, a `timeLimit` per build and a `stopHandle` to stop one from another thread).
`swift test` in that folder builds a cube, a multi-file project with text and a profile, and an
assert failure with its line. See `core/swift/README.md`.
