'use strict';
const vscode = require('vscode');
const path = require('node:path');
const fs = require('node:fs');
const lib = require('./lib/expand.js');

let output;
let extensionPath = '';

function config() {
  const cfg = vscode.workspace.getConfiguration('algocopy');
  const folders = vscode.workspace.workspaceFolders || [];
  const folder = folders[0];
  return {
    cfg,
    workspaceRoot: folder ? folder.uri.fsPath : undefined,
    workspaceRoots: folders.map((f) => f.uri.fsPath),
  };
}

// Picks the lines worth showing in a notification: the first real error plus the
// note that explains it.  Diagnostics that live in a system header are left to
// the output channel, they never name something the user can edit.
function describeFailure(result, file) {
  const lines = String(result.stderr || '').split(/\r?\n/).filter((line) => line.trim().length > 0);
  if (lines.length === 0) return 'AlgoCopy 展开失败（退出码 ' + result.code + '）：' + file;
  const at = lines.findIndex((line) => line.includes(': error: '));
  if (at < 0) return lines.slice(0, 3).join('\n');
  const picked = [lines[at]];
  const next = lines[at + 1];
  if (next && next.includes(': note: ')) picked.push(next);
  return picked.join('\n');
}

async function runExpandFlow(mode) {
  const editor = vscode.window.activeTextEditor;
  if (!editor) {
    vscode.window.showWarningMessage('AlgoCopy：请先打开一个 C++ 文件。');
    return;
  }
  const document = editor.document;
  if (document.languageId !== 'cpp' && document.languageId !== 'c') {
    vscode.window.showWarningMessage('AlgoCopy：当前文件不是 C/C++ 文件。');
    return;
  }
  if (document.uri.scheme !== 'file') {
    vscode.window.showWarningMessage('AlgoCopy：请先把文件保存到磁盘。');
    return;
  }
  const file = document.uri.fsPath;
  const { cfg, workspaceRoot, workspaceRoots } = config();
  if (document.isDirty && cfg.get('saveBeforeExpand', true)) {
    const saved = await document.save();
    if (!saved) {
      vscode.window.showErrorMessage('AlgoCopy：保存失败，已取消展开。');
      return;
    }
  }
  const vars = {
    workspaceFolder: workspaceRoot || path.dirname(file),
    workspaceRoot: workspaceRoot || path.dirname(file),
    fileDirname: path.dirname(file),
    file: file,
  };
  const resolved = lib.resolveExecutable({
    configured: cfg.get('executablePath', ''),
    workspaceRoot,
    workspaceRoots,
    extensionPath,
    env: process.env,
  });
  output.appendLine('[algocopy] executable: ' + resolved.executable);
  const options = {
    executable: resolved.executable,
    std: cfg.get('std', 'c++17'),
    includePaths: lib.resolveIncludePaths(cfg.get('includePaths', []), workspaceRoot, vars),
    defines: cfg.get('defines', ['ONLINE_JUDGE']),
    undefs: cfg.get('undefines', []),
    noDefaultDefines: (cfg.get('defines', ['ONLINE_JUDGE']) || []).length === 0,
    target: cfg.get('target', ''),
    keepConditions: cfg.get('keepConditions', false),
    verify: cfg.get('verify', false),
    cwd: path.dirname(file),
    timeoutMs: 60000,
  };
  output.appendLine('[' + new Date().toISOString() + '] ' + options.executable + ' ' +
                    lib.buildArgs(file, options).join(' '));
  try {
    const result = await lib.runExpand(file, options);
    if (result.stderr && result.stderr.trim().length > 0) output.appendLine(result.stderr.trim());
    if (result.code !== 0) {
      const message = describeFailure(result, file);
      output.show(true);
      vscode.window.showErrorMessage('AlgoCopy 展开失败：' + message);
      return;
    }
    if (!result.stdout || result.stdout.length === 0) {
      vscode.window.showErrorMessage('AlgoCopy：展开结果为空，未复制。');
      return;
    }
    if (mode === 'file') {
      const target = path.join(path.dirname(file),
        path.basename(file, path.extname(file)) + '.algocopy.cpp');
      try {
        fs.writeFileSync(target, result.stdout, 'utf8');
      } catch (err) {
        vscode.window.showErrorMessage('AlgoCopy：写入文件失败（' + (err && err.message) + '）');
        return;
      }
      const { lines, chars } = lib.stats(result.stdout);
      const doc = await vscode.workspace.openTextDocument(target);
      await vscode.window.showTextDocument(doc);
      vscode.window.setStatusBarMessage('AlgoCopy：已写入 ' + target + '（' + lines + ' 行 / ' + chars + ' 字符）', 5000);
      vscode.window.showInformationMessage('AlgoCopy：已写入 ' + target);
      return;
    }
    await vscode.env.clipboard.writeText(result.stdout);
    const { lines, chars } = lib.stats(result.stdout);
    if (cfg.get('showStats', true)) {
      vscode.window.setStatusBarMessage('AlgoCopy：已复制到剪贴板（' + lines + ' 行 / ' + chars + ' 字符）', 5000);
      vscode.window.showInformationMessage('AlgoCopy：已复制到剪贴板（' + lines + ' 行 / ' + chars + ' 字符）');
    } else {
      vscode.window.setStatusBarMessage('AlgoCopy：已复制到剪贴板', 5000);
    }
  } catch (err) {
    const reason = err && err.message ? err.message : String(err);
    output.appendLine(reason);
    output.show(true);
    vscode.window.showErrorMessage(
      'AlgoCopy：无法运行展开工具（' + reason + '）。已尝试：' + resolved.tried.join('; ') +
      '。可在设置 algocopy.executablePath 中指定本机可用的 algocopy（Windows：algocopy.exe；Linux/macOS：algocopy）。当前平台：' + process.platform + '。');
  }
}

async function expand() {
  return runExpandFlow('clipboard');
}

async function expandToFile() {
  return runExpandFlow('file');
}

function activate(context) {
  extensionPath = context.extensionPath;
  output = vscode.window.createOutputChannel('AlgoCopy');
  context.subscriptions.push(output);
  context.subscriptions.push(vscode.commands.registerCommand('algocopy.expand', expand));
  context.subscriptions.push(vscode.commands.registerCommand('algocopy.expandToFile', expandToFile));
  context.subscriptions.push(vscode.commands.registerCommand('algocopy.showOutput', () => output.show(true)));
}

function deactivate() {}

module.exports = { activate, deactivate };
