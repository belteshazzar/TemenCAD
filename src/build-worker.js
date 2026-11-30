/**
 * Node worker thread for headless builds with a time limit (headless.js). A build runs on the wasm core
 * synchronously, so nothing on its own thread can stop a script that never ends; here the parent can:
 * it terminates this worker when the time is up. Messages: { id, files, memoryLimit } in;
 * { id, type: 'log' | 'warn', ... } during the run, then { id, type: 'result', result } or
 * { id, type: 'error', message, trace } out.
 */
import { parentPort } from 'node:worker_threads';
import { initCore, runScriptCore } from './core-runner.js';

parentPort.on('message', async ({ id, files, memoryLimit }) => {
  try {
    const rt = await initCore();
    if (memoryLimit != null) rt.setMemoryLimit(memoryLimit);
    const result = await runScriptCore(files, (m) => parentPort.postMessage({ id, ...m }));
    const transfer = result.meshes.flatMap((m) => [m.positions.buffer, m.indices.buffer]);
    parentPort.postMessage({ id, type: 'result', result }, transfer);
  } catch (err) {
    parentPort.postMessage({ id, type: 'error', message: err.message ?? String(err), trace: err.trace ?? [] });
  }
});
