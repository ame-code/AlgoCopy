// 扩展的真实激活测试：用一套最小的 vscode API 桩加载 extension.js，调用 activate()
// 注册的命令，并让它跑真正的 CLI 展开。这样能在不启动 VS Code 宿主的前提下覆盖
// 「激活 → 注册命令 → 读取配置 → 调 CLI → 剪贴板/写文件/失败反馈」整条控制流。
const assert = require('node:assert');
const Module = require('node:module');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');

const root = path.resolve(__dirname, '..', '..', '..');
const extDir = path.resolve(__dirname, '..');
const exe = path.join(root, 'build', process.platform === 'win32' ? 'algocopy.exe' : 'algocopy');
assert.ok(fs.existsSync(exe), 'build/algocopy is missing; build the CLI first');

// 把 t14 用例复制到临时目录，避免写文件模式污染仓库、也让路径完全可控。
const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'algocopy-act-'));
const caseDir = path.join(tmp, 't14');
fs.cpSync(path.join(root, 'tests', 'cases', 't14'), caseDir, { recursive: true });
const mainFile = path.join(caseDir, 'main.cpp');

const messages = { info: [], error: [], warn: [] };
let clipboard = '';
let opened = [];
const cfgValues = {
  executablePath: exe,
  includePaths: [],
  defines: ['ONLINE_JUDGE'],
  undefines: [],
  std: 'c++17',
  target: '',
  keepConditions: false,
  verify: false,
  showStats: true,
  saveBeforeExpand: false,
};
const configuration = { get: (key, def) => (key in cfgValues ? cfgValues[key] : def) };

const vscodeStub = {
  workspace: {
    getConfiguration: () => configuration,
    workspaceFolders: [],
    openTextDocument: async (target) => ({ uri: { fsPath: target } }),
  },
  window: {
    activeTextEditor: null,
    createOutputChannel: () => ({ appendLine() {}, show() {}, dispose() {} }),
    showErrorMessage: (m) => { messages.error.push(m); return Promise.resolve(); },
    showWarningMessage: (m) => { messages.warn.push(m); return Promise.resolve(); },
    showInformationMessage: (m) => { messages.info.push(m); return Promise.resolve(); },
    setStatusBarMessage: () => {},
    showTextDocument: async (doc) => { opened.push(doc.uri.fsPath); return doc; },
  },
  commands: {
    handlers: {},
    registerCommand(id, fn) { vscodeStub.commands.handlers[id] = fn; return { dispose() {} }; },
  },
  env: { clipboard: { writeText: async (text) => { clipboard = text; } } },
};

const origLoad = Module._load;
Module._load = function (request, ...rest) {
  if (request === 'vscode') return vscodeStub;
  return origLoad.call(this, request, ...rest);
};

const extension = require(path.join(extDir, 'extension.js'));
const context = { extensionPath: extDir, subscriptions: [] };
extension.activate(context);

function fakeEditor(file) {
  return {
    document: {
      languageId: 'cpp',
      uri: { scheme: 'file', fsPath: file },
      isDirty: false,
      save: async () => true,
    },
  };
}

(async () => {
  // 1) 命令都已注册。
  for (const id of ['algocopy.expand', 'algocopy.expandToFile', 'algocopy.showOutput']) {
    assert.strictEqual(typeof vscodeStub.commands.handlers[id], 'function', 'command not registered: ' + id);
  }

  // 2) 复制到剪贴板这条主路径。
  vscodeStub.window.activeTextEditor = fakeEditor(mainFile);
  await vscodeStub.commands.handlers['algocopy.expand']();
  assert.ok(clipboard.includes('int used_add(int a, int b)'), 'clipboard missing expanded code');
  assert.ok(!clipboard.includes('unused_mul'), 'dead code leaked into clipboard');
  assert.ok(!/#\s*include\s*"/.test(clipboard), 'user include left in expanded output');
  assert.strictEqual(messages.error.length, 0, 'unexpected error: ' + messages.error.join('; '));

  // 3) 写入同目录文件这条路径。
  await vscodeStub.commands.handlers['algocopy.expandToFile']();
  const written = path.join(caseDir, 'main.algocopy.cpp');
  assert.ok(fs.existsSync(written), 'expandToFile did not write the sibling file');
  assert.ok(fs.readFileSync(written, 'utf8').includes('int used_add(int a, int b)'),
    'written file missing expanded code');
  assert.ok(opened.includes(written), 'expandToFile did not open the written file');

  // 4) 可执行文件不可用时的失败反馈：应弹错误通知，且不写入剪贴板。
  clipboard = '';
  cfgValues.executablePath = extDir;  // 一个存在的目录，spawn 它必然失败
  vscodeStub.window.activeTextEditor = fakeEditor(mainFile);
  await vscodeStub.commands.handlers['algocopy.expand']();
  assert.ok(messages.error.length >= 1, 'a broken executable must surface an error message');
  assert.strictEqual(clipboard, '', 'must not copy anything when expansion fails');

  fs.rmSync(tmp, { recursive: true, force: true });
  console.log('extension activation test passed');
})().catch((err) => {
  fs.rmSync(tmp, { recursive: true, force: true });
  console.error(err);
  process.exit(1);
});
