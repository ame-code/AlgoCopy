'use strict';
// Pure Node helpers shared by the extension and its smoke tests.
const { spawn } = require('node:child_process');
const fs = require('node:fs');
const path = require('node:path');

// Replaces ${name} placeholders using the given map; unknown ones are kept.
function expandVariables(value, vars) {
  return String(value).replace(/\$\{([A-Za-z0-9_]+)\}/g, (whole, name) =>
    Object.prototype.hasOwnProperty.call(vars, name) ? vars[name] : whole);
}

// Windows 盘符/UNC 与 POSIX 绝对路径都认，跨平台判断，避免在测试机上误判。
function isAbsolutePathLike(p) {
  return path.isAbsolute(p) || /^[A-Za-z]:[\\/]/.test(p) || /^\\\\/.test(p);
}

// 展开 include 路径里的 VS Code 占位符与环境变量（与 CLI 的 expandEnv 对齐）：
//   ${NAME} 先查 VS Code 变量表，再查环境变量；$NAME 与 %NAME% 只查环境变量；
//   开头的 ~ 用 HOME/USERPROFILE 展开。未知占位符原样保留，交给 CLI 再判断。
function expandIncludeEntry(value, vars, env) {
  const home = (env && (env.HOME || env.USERPROFILE)) || '';
  let out = '';
  for (let i = 0; i < value.length;) {
    const ch = value[i];
    if (ch === '~' && i === 0 && home) {
      out += home;
      i += 1;
      continue;
    }
    if (ch === '$' && value[i + 1] === '{') {
      const close = value.indexOf('}', i + 2);
      if (close !== -1) {
        const name = value.slice(i + 2, close);
        if (vars && Object.prototype.hasOwnProperty.call(vars, name)) {
          out += vars[name];
        } else if (env && Object.prototype.hasOwnProperty.call(env, name)) {
          out += env[name];
        } else {
          out += value.slice(i, close + 1);
        }
        i = close + 1;
        continue;
      }
    }
    if (ch === '$' && i + 1 < value.length && /[A-Za-z_]/.test(value[i + 1])) {
      let j = i + 1;
      while (j < value.length && /[A-Za-z0-9_]/.test(value[j])) j += 1;
      const name = value.slice(i + 1, j);
      if (env && Object.prototype.hasOwnProperty.call(env, name)) out += env[name];
      else out += value.slice(i, j);
      i = j;
      continue;
    }
    if (ch === '%') {
      const close = value.indexOf('%', i + 1);
      if (close !== -1 && close > i + 1) {
        const name = value.slice(i + 1, close);
        if (env && Object.prototype.hasOwnProperty.call(env, name)) {
          out += env[name];
          i = close + 1;
          continue;
        }
      }
    }
    out += ch;
    i += 1;
  }
  return out;
}

// 先展开占位符/环境变量，再判断绝对相对：绝对路径（含环境变量展开出的绝对路径）
// 直接规范化，相对路径才按工作区根补前缀。旧实现先 path.resolve() 再让 CLI 展开
// 环境变量，`${VAR}` 会被拼成 `<workspace>\${VAR}`，绝对 include 目录永远找不到。
function resolveIncludePaths(includePaths, workspaceRoot, vars, env) {
  const environment = env || process.env;
  const root = workspaceRoot || process.cwd();
  const out = [];
  for (const entry of includePaths || []) {
    if (!entry) continue;
    const expanded = expandIncludeEntry(String(entry), vars, environment);
    out.push(isAbsolutePathLike(expanded) ? path.normalize(expanded) : path.resolve(root, expanded));
  }
  return out;
}

// Looks a bare program name up on PATH without spawning anything, so the caller
// can report a precise 'not found' instead of a bare ENOENT.
function lookPath(name, env) {
  if (name.includes('/') || name.includes('\\')) return fs.existsSync(name) ? name : undefined;
  const pathVar = (env && (env.PATH || env.Path)) || '';
  const suffixes = process.platform === 'win32' ? ['', '.exe'] : [''];
  for (const dir of pathVar.split(path.delimiter)) {
    if (!dir) continue;
    for (const suffix of suffixes) {
      const candidate = path.join(dir, name + suffix);
      if (fs.existsSync(candidate)) return candidate;
    }
  }
  return undefined;
}

// Resolution order: explicit setting, ALGOCOPY_EXE, the copy bundled in the
// installation, the workspace's build/ directory, then PATH. Every candidate
// that was considered is returned so failures can say exactly what was tried.
function resolveExecutable(options) {
  const opts = options || {};
  const env = opts.env || process.env;
  const platform = opts.platform || process.platform;
  // Windows 版是 algocopy.exe（PE）；POSIX 上必须是原生的 algocopy。
  // 不能在 Linux/macOS 上回退到 algocopy.exe——那是 Windows 程序，spawn 会 EACCES/ENOEXEC。
  const names = platform === 'win32' ? ['algocopy.exe', 'algocopy'] : ['algocopy'];
  const vars = { workspaceFolder: opts.workspaceRoot || '', workspaceRoot: opts.workspaceRoot || '' };
  const tried = [];
  if (opts.configured) {
    const expanded = expandVariables(opts.configured, vars);
    const resolved = opts.workspaceRoot ? path.resolve(opts.workspaceRoot, expanded) : expanded;
    tried.push(resolved);
    if (fs.existsSync(resolved)) return { executable: resolved, tried };
  }
  if (env.ALGOCOPY_EXE) {
    tried.push(env.ALGOCOPY_EXE);
    if (fs.existsSync(env.ALGOCOPY_EXE)) return { executable: env.ALGOCOPY_EXE, tried };
  }
  if (opts.extensionPath) {
    for (const name of names) {
      const bundled = path.join(opts.extensionPath, 'bin', name);
      tried.push(bundled);
      if (fs.existsSync(bundled)) return { executable: bundled, tried };
    }
    if (platform !== 'win32') {
      const winBundled = path.join(opts.extensionPath, 'bin', 'algocopy.exe');
      if (fs.existsSync(winBundled)) tried.push(winBundled + '（Windows 版，无法在 ' + platform + ' 运行）');
    }
  }
  for (const root of opts.workspaceRoots || (opts.workspaceRoot ? [opts.workspaceRoot] : [])) {
    for (const name of names) {
      const built = path.join(root, 'build', name);
      tried.push(built);
      if (fs.existsSync(built)) return { executable: built, tried };
    }
  }
  for (const name of names) {
    const onPath = lookPath(name, env);
    if (onPath) return { executable: onPath, tried };
  }
  tried.push(names[0] + ' (PATH)');
  return { executable: names[0], tried };
}

function findExecutable(configured, workspaceRoot, extra) {
  return resolveExecutable({ configured, workspaceRoot: workspaceRoot, workspaceRoots: extra && extra.workspaceRoots,
    extensionPath: extra && extra.extensionPath, env: extra && extra.env }).executable;
}
function buildArgs(file, options) {
  const args = [file];
  if (options.std) args.push('--std=' + options.std);
  for (const dir of options.includePaths || []) args.push('-I' + dir);
  for (const def of options.defines || []) args.push('-D' + def);
  for (const undef of options.undefs || []) args.push('-U' + undef);
  if (options.noDefaultDefines) args.push('--no-default-defines');
  if (options.target) args.push('--target=' + options.target);
  if (options.keepConditions) args.push('--keep-conditions');
  if (options.verify) args.push('--verify');
  return args;
}

// Runs the CLI once; resolves with { code, stdout, stderr } or rejects on spawn errors.
function runExpand(file, options) {
  return new Promise((resolve, reject) => {
    const exe = options.executable;
    // POSIX 上不能运行 Windows 的 .exe（PE）。给出可操作的报错，而不是裸 EACCES。
    if (process.platform !== 'win32' && /\.exe$/i.test(exe)) {
      reject(new Error('当前是 Windows 版 algocopy.exe，无法在 ' + process.platform +
        ' 上运行；请构建/安装 Linux 版 algocopy，并在 algocopy.executablePath 指向它'));
      return;
    }
    // VSIX 从 Windows 打包会丢失可执行位；POSIX 下 spawn 前补上 +x。
    if (process.platform !== 'win32') {
      try {
        const st = fs.statSync(exe);
        if ((st.mode & 0o111) === 0) fs.chmodSync(exe, st.mode | 0o755);
      } catch (_) { /* 不存在时交给 spawn 报错 */ }
    }
    const args = buildArgs(file, options);
    const child = spawn(exe, args, { cwd: options.cwd || path.dirname(file), windowsHide: true });
    let stdout = '';
    let stderr = '';
    const timer = setTimeout(() => {
      child.kill();
      reject(new Error('algocopy timed out after ' + (options.timeoutMs || 60000) + 'ms'));
    }, options.timeoutMs || 60000);
    // 流式 UTF-8 解码：多字节字符可能被拆到两个 data 块里，
    // 逐块 Buffer->string 会产生替换字符。交给流的解码器按码点拼接。
    child.stdout.setEncoding('utf8');
    child.stderr.setEncoding('utf8');
    child.stdout.on('data', (chunk) => { stdout += chunk; });
    child.stderr.on('data', (chunk) => { stderr += chunk; });
    child.on('error', (err) => { clearTimeout(timer); reject(err); });
    child.on('close', (code) => { clearTimeout(timer); resolve({ code, stdout, stderr }); });
  });
}

function stats(text) {
  const lines = text.length === 0 ? 0 : text.split('\n').length - (text.endsWith('\n') ? 1 : 0);
  return { lines, chars: text.length };
}

module.exports = { expandVariables, expandIncludeEntry, isAbsolutePathLike, resolveIncludePaths, lookPath, resolveExecutable, findExecutable, buildArgs, runExpand, stats };
