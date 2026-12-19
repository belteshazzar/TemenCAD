// Writes ios/TemenCAD/Resources/licenses.json: the open-source software in the app with each
// licence's full text, for Settings > Open-source licences. The texts are read from where the code
// is (the submodules, core/third_party, src/assets); the two that are not in this repository are
// kept beside this script (Clipper2 is fetched by Manifold's build, the Unicode data is built into
// lamassu's tables). Run through ios/scripts/sync-resources.sh after adding or updating a dependency.
import { readFileSync, writeFileSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';

const root = join(dirname(fileURLToPath(import.meta.url)), '../..');
const read = (path) => readFileSync(join(root, path), 'utf8').replace(/\r\n/g, '\n').trim();

// stb's licence is the comment that ends each header
const stbLicense = (path) => {
  const text = read(path);
  const start = text.lastIndexOf('This software is available under 2 licenses');
  if (start < 0) throw new Error(`${path}: no licence block`);
  return text.slice(start).replace(/\n-{20,}\n\*\/\s*$/, '').trim();
};

const components = [
  { name: 'TemenCAD', license: 'BSD 2-Clause', url: 'https://github.com/belteshazzar/TemenCAD',
    about: 'The modelling core, the editor and this app.', text: read('LICENSE') },
  { name: 'Manifold', license: 'Apache 2.0', url: 'https://github.com/elalish/manifold',
    about: 'The geometry kernel: booleans, hulls, offsets and meshes. Includes a convex hull derived from the public domain work of Antti Kuukka.',
    text: `Copyright The Manifold Authors.\n\n${read('third_party/manifold/AUTHORS')}\n\n${read('third_party/manifold/LICENSE')}` },
  { name: 'Clipper2', license: 'Boost 1.0', url: 'https://github.com/AngusJohnson/Clipper2',
    about: '2D polygon clipping and offsetting, used by Manifold for sketches. Copyright Angus Johnson.',
    text: read('ios/scripts/licenses/Clipper2-LICENSE.txt') },
  { name: 'lamassu-js', license: 'MIT', url: 'https://github.com/mdy-docs/lamassu-js',
    about: 'The JavaScript engine that runs model scripts.', text: read('third_party/lamassu-js/LICENSE') },
  { name: 'baru-re', license: 'MIT', url: 'https://github.com/mdy-docs/lamassu-js',
    about: 'The regular expression engine in lamassu-js.', text: read('third_party/lamassu-js/third_party/baru-re/LICENSE') },
  { name: 'musl libc and Arm Optimized Routines (math)', license: 'MIT and others', url: 'https://musl.libc.org',
    about: 'The math functions in lamassu-js (sin, exp, pow and the rest), so results are the same on every device. They come from musl, whose notice follows; it covers the FreeBSD and Sun Microsystems code they derive from and Arm\'s pow.',
    text: read('third_party/lamassu-js/src/runtime/fdlibm/NOTICE') },
  { name: 'Unicode Character Database', license: 'Unicode License v3', url: 'https://www.unicode.org/license.txt',
    about: 'Tables for case mapping, normalization and regular expression properties in lamassu-js and baru-re are generated from Unicode data.',
    text: read('ios/scripts/licenses/Unicode-LICENSE.txt') },
  { name: 'miniz', license: 'MIT', url: 'https://github.com/richgel999/miniz',
    about: 'Reads and writes .temen and 3MF archives.', text: read('core/third_party/miniz/LICENSE') },
  { name: 'stb_truetype', license: 'MIT or public domain', url: 'https://github.com/nothings/stb',
    about: 'Reads fonts for text and lettering.', text: stbLicense('core/third_party/stb_truetype.h') },
  { name: 'stb_image', license: 'MIT or public domain', url: 'https://github.com/nothings/stb',
    about: 'Reads PNG and JPEG images for heightmaps and lithophanes.', text: stbLicense('core/third_party/stb_image.h') },
  { name: 'Inter', license: 'SIL Open Font License 1.1', url: 'https://github.com/rsms/inter',
    about: 'Bundled font (Inter and Inter Bold) for text in models.', text: read('src/assets/Inter-LICENSE.txt') },
  { name: 'Nunito', license: 'SIL Open Font License 1.1', url: 'https://github.com/googlefonts/nunito',
    about: 'Bundled font (Nunito Bold) for text in models.', text: read('src/assets/Nunito-LICENSE.txt') },
  { name: 'Source Serif 4', license: 'SIL Open Font License 1.1', url: 'https://github.com/adobe-fonts/source-serif',
    about: 'Bundled font for text in models.', text: read('src/assets/SourceSerif4-LICENSE.txt') },
  { name: 'JetBrains Mono', license: 'SIL Open Font License 1.1', url: 'https://github.com/JetBrains/JetBrainsMono',
    about: 'Bundled font for text in models.', text: read('src/assets/JetBrainsMono-LICENSE.txt') },
];

for (const c of components) if (c.text.length < 200) throw new Error(`${c.name}: the licence text is missing`);
const out = join(root, 'ios/TemenCAD/Resources/licenses.json');
writeFileSync(out, JSON.stringify(components, null, 1) + '\n');
console.log(`synced licenses.json (${components.length} components)`);
