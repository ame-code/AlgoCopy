// Smoke test for the pure-Node part of the extension (no VS Code needed).
const assert = require('node:assert');
const path = require('node:path');
const lib = require('../lib/expand.js');

const root = path.resolve(__dirname, '..', '..', '..');
const caseDir = path.join(root, 'tests', 'cases', 't14');
const file = path.join(caseDir, 'main.cpp');

const fs = require('node:fs');

// --- manifest consistency: every declared command / key / setting must be wired up.
const manifestDir = path.resolve(__dirname, '..');
const manifest = JSON.parse(fs.readFileSync(path.join(manifestDir, 'package.json'), 'utf8'));
const source = fs.readFileSync(path.join(manifestDir, 'extension.js'), 'utf8');
assert.ok(fs.existsSync(path.join(manifestDir, manifest.main)), 'main entry is missing');
for (const command of manifest.contributes.commands) {
  assert.ok(source.includes("registerCommand('" + command.command + "'"), 'unregistered command: ' + command.command);
}
for (const binding of manifest.contributes.keybindings) {
  assert.ok(manifest.contributes.commands.some((c) => c.command === binding.command),
    'keybinding for unknown command: ' + binding.command);
}
for (const [key, schema] of Object.entries(manifest.contributes.configuration.properties)) {
  const name = key.replace('algocopy.', '');
  assert.ok(source.includes("'" + name + "'"), 'setting declared but never read: ' + key);
  assert.ok(schema.type, 'setting without a type: ' + key);
}
for (const event of manifest.activationEvents || []) {
  assert.ok(event.startsWith('onCommand:'), 'unexpected activation event: ' + event);
  assert.ok(manifest.contributes.commands.some((c) => c.command === event.slice('onCommand:'.length)),
    'activation event for unknown command: ' + event);
}

const ws = path.join(root, 'tmp-ws');
assert.strictEqual(lib.expandVariables('${workspaceFolder}/inc', { workspaceFolder: ws }), ws + '/inc');
assert.deepStrictEqual(lib.resolveIncludePaths(['inc', '${workspaceFolder}/x'], ws, { workspaceFolder: ws }),
  [path.join(ws, 'inc'), path.join(ws, 'x')]);
const exe = lib.findExecutable('', root);
assert.ok(exe.endsWith('algocopy.exe') || exe.endsWith('algocopy'), exe);
assert.deepStrictEqual(lib.buildArgs('m.cpp', { std: 'c++17', includePaths: ['i1'], defines: ['ONLINE_JUDGE'] }),
  ['m.cpp', '--std=c++17', '-Ii1', '-DONLINE_JUDGE']);
// 新增的开关必须真的传到 CLI，否则用户在设置里勾了也不生效。
assert.deepStrictEqual(
  lib.buildArgs('m.cpp', { std: 'c++26', target: 'x86_64-w64-windows-gnu', keepConditions: true, verify: true }),
  ['m.cpp', '--std=c++26', '--target=x86_64-w64-windows-gnu', '--keep-conditions', '--verify']);

// --- executable resolution order: setting > ALGOCOPY_EXE > bundled > workspace build > PATH.
const os = require('node:os');
const tmpRoot = fs.mkdtempSync(path.join(os.tmpdir(), 'algocopy-res-'));
const fake = (dir, name) => {
  const p = path.join(tmpRoot, dir, name);
  fs.mkdirSync(path.dirname(p), { recursive: true });
  fs.writeFileSync(p, '');
  return p;
};
const extBin = fake('ext/bin', 'algocopy.exe');
const wsBuild = fake('ws/build', 'algocopy.exe');
const configuredPath = fake('cfg', 'my-algocopy.exe');
const base = { extensionPath: path.join(tmpRoot, 'ext'), workspaceRoots: [path.join(tmpRoot, 'ws')], env: {} };
assert.strictEqual(lib.resolveExecutable({ ...base, configured: configuredPath }).executable, configuredPath,
  'an explicit setting must win');
assert.strictEqual(lib.resolveExecutable({ ...base, configured: configuredPath, env: { ALGOCOPY_EXE: wsBuild } }).executable,
  configuredPath, 'the setting must win over ALGOCOPY_EXE');
assert.strictEqual(lib.resolveExecutable({ ...base, env: { ALGOCOPY_EXE: configuredPath } }).executable, configuredPath,
  'ALGOCOPY_EXE must win over the bundled copy');
assert.strictEqual(lib.resolveExecutable(base).executable, extBin, 'the bundled copy must win over the workspace build');
assert.strictEqual(lib.resolveExecutable({ workspaceRoots: base.workspaceRoots, env: {} }).executable, wsBuild,
  'the workspace build/ directory must be used without a bundle');
const missing = lib.resolveExecutable({ env: {}, platform: 'win32' });
assert.strictEqual(missing.executable, 'algocopy.exe');
assert.ok(missing.tried.some((t) => t.includes('PATH')), 'the PATH fallback must be reported: ' + missing.tried.join('; '));
fs.rmSync(tmpRoot, { recursive: true, force: true });

const options = { executable: exe, std: 'c++17', includePaths: [caseDir], defines: ['ONLINE_JUDGE'], cwd: caseDir };

(async () => {
  const first = await lib.runExpand(file, options);
  assert.strictEqual(first.code, 0, first.stderr);
  assert.ok(first.stdout.includes('int used_add(int a, int b)'), first.stdout);
  assert.ok(!first.stdout.includes('unused_mul'), first.stdout);
  assert.ok(!/#\s*include\s*"/.test(first.stdout), 'user include left in output');
  const { lines, chars } = lib.stats(first.stdout);
  assert.ok(lines > 3 && chars > 30, JSON.stringify({ lines, chars }));

  // Include paths may reference environment variables; the CLI expands them.
  process.env.ALGOCOPY_SMOKE_INC = caseDir;
  const viaEnv = await lib.runExpand(file, { ...options, includePaths: ['$' + '{ALGOCOPY_SMOKE_INC}'] });
  assert.strictEqual(viaEnv.code, 0, viaEnv.stderr);
  assert.strictEqual(viaEnv.stdout, first.stdout, 'env-based include path changed the result');

  // Failure paths: the CLI must report path:line and never be mistaken for success.
  const missing = await lib.runExpand(path.join(caseDir, 'does-not-exist.cpp'), options);
  assert.notStrictEqual(missing.code, 0, 'missing input file reported success');
  assert.ok(/does-not-exist\.cpp:\d+:\d+: error:/.test(missing.stderr), missing.stderr);

  let spawnFailed = false;
  try {
    await lib.runExpand(file, { ...options, executable: path.join(caseDir, 'no-such-algocopy.exe') });
  } catch (err) {
    spawnFailed = true;
  }
  assert.ok(spawnFailed, 'a missing executable must reject, not resolve');

  console.log('extension smoke test passed (' + lines + ' lines, ' + chars + ' chars)');
})().catch((err) => { console.error(err); process.exit(1); });
