/**
 * Build projects in Node without a browser: used by the command-line tool and by the catalogue's CI.
 *   const { meshes, tris, ms, annotations, profile } = await buildProject(project, { onLog, onWarn });
 * Runs on the TemenCAD core (core/wasm), started once per process; fonts are built into it.
 */
import { readFileSync, existsSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { Worker } from 'node:worker_threads';
import { initCore, runScriptCore, ScriptError } from './core-runner.js';
import { Project, ENTRY, PROJECT_EXT, ACCEPTED_EXT, extOf, findImports, resolveImport, isScript, isTextFile } from './project.js';

const ROOT = resolve(dirname(fileURLToPath(import.meta.url)), '..');

/** Start the core (idempotent). Kept under its old name for callers that initialised the engine themselves. */
export function initEngine() { return initCore(); }

/**
 * Build a Project. Rejects with a ScriptError ({ message, file, line, trace }) on failure.
 * `timeout` (seconds) runs the build on a worker thread that is ended when the time is up, so a script
 * that never finishes cannot hang the process: the build then fails with "The build took longer than
 * N s and was stopped". `memoryLimit` (bytes) is the build's memory limit (the core's default when
 * omitted; 0 = up to what WebAssembly can address). The core on this thread is started either way, for
 * callers that render afterwards.
 */
export async function buildProject(project, { onLog = () => {}, onWarn = () => {}, timeout = 0, memoryLimit = null } = {}) {
  const rt = await initCore();
  const post = (m) => { if (m.type === 'log') onLog(m.text); else if (m.type === 'warn') onWarn(m); };
  if (!(timeout > 0)) {
    if (memoryLimit != null) rt.setMemoryLimit(memoryLimit);
    return runScriptCore(project.toFiles(), post);
  }
  return buildInWorker(project.toFiles(), post, timeout, memoryLimit);
}

/* One worker for every timed build; a build that runs out of time takes it with it. */
let worker = null, nextId = 0;
function buildInWorker(files, post, timeout, memoryLimit) {
  if (!worker) worker = new Worker(new URL('./build-worker.js', import.meta.url));
  const w = worker, id = ++nextId;
  w.ref();
  return new Promise((resolve, reject) => {
    const done = () => { clearTimeout(timer); w.off('message', onMessage); w.off('error', onError); w.off('exit', onExit); if (worker === w) w.unref(); };
    const onMessage = (m) => {
      if (m.id !== id) return;
      if (m.type === 'result') { done(); resolve(m.result); }
      else if (m.type === 'error') { done(); reject(new ScriptError(m.message, m.trace ?? [])); }
      else post(m);
    };
    const lost = (message) => { done(); if (worker === w) worker = null; reject(new ScriptError(message, [])); };
    const onError = (err) => lost(`The TemenCAD core failed: ${err?.message ?? err}`);
    const onExit = (code) => lost(`The TemenCAD core stopped unexpectedly (exit code ${code})`);
    const timer = setTimeout(() => {
      done();
      if (worker === w) worker = null;
      w.terminate();
      reject(new ScriptError(`The build took longer than ${timeout} s and was stopped`, []));
    }, timeout * 1000);
    w.on('message', onMessage);
    w.on('error', onError);
    w.on('exit', onExit);
    w.postMessage({ id, files, memoryLimit });
  });
}

/** A project from a script on disk: the script becomes main.js and its imports are read relative to it, recursively. */
export function projectFromDisk(entryPath) {
  const root = dirname(entryPath);
  const project = new Project();
  const visit = (name, diskPath) => {
    if (project.has(name)) return;
    if (!existsSync(diskPath)) { if (name === ENTRY) throw new Error(`${diskPath}: no such file`); return; } // the module builder reports missing imports with the importing line
    let content = isTextFile(name) ? readFileSync(diskPath, 'utf8') : readFileSync(diskPath);
    if (content instanceof Buffer) content = content.buffer.slice(content.byteOffset, content.byteOffset + content.byteLength);
    project.set(name, content);
    if (!isScript(name)) return;
    for (const im of findImports(content)) {
      const target = resolveImport(im.spec, name);
      if (target) visit(target, join(root, target));
    }
  };
  visit(ENTRY, entryPath);
  return project;
}

/** Load a .temen archive or a script (with its folder's imports) as a Project. */
export function loadProject(path) {
  const p = resolve(path);
  return p.toLowerCase().endsWith(PROJECT_EXT) ? Project.fromZip(readFileSync(p)) : projectFromDisk(p);
}

/** A project folder as a Project: every accepted file under `dir` (used to package a folder for the catalogue). */
export function projectFromFolder(dir, { readdirSync, statSync } = {}) {
  const fs = { readdirSync, statSync };
  const project = new Project();
  const walk = (rel) => {
    for (const entry of fs.readdirSync(join(dir, rel))) {
      if (entry.startsWith('.') || entry === 'node_modules') continue;
      const relPath = rel ? `${rel}/${entry}` : entry;
      if (fs.statSync(join(dir, relPath)).isDirectory()) { walk(relPath); continue; }
      if (!ACCEPTED_EXT.includes(extOf(relPath))) continue; // manifest.json is accepted
      if (['thumb.png', 'preview.png'].includes(entry)) continue; // renders of the package, not part of it
      try {
        const b = readFileSync(join(dir, relPath));
        project.set(relPath, isTextFile(relPath) ? b.toString('utf8') : b.buffer.slice(b.byteOffset, b.byteOffset + b.byteLength));
      } catch { /* unsupported extension */ }
    }
  };
  walk('');
  return project;
}
