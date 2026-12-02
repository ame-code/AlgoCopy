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

function resolveIncludePaths(includePaths, workspaceRoot, vars) {
  const out = [];
  for (const entry of includePaths || []) {
    if (!entry) continue;
    const expanded = expandVariables(entry, vars);
    // resolve() also normalizes separators for paths that are already absolute.
    out.push(path.resolve(workspaceRoot || process.cwd(), expanded));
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
  const names = platform === 'win32' ? ['algocopy.exe', 'algocopy'] : ['algocopy', 'algocopy.exe'];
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
    const args = buildArgs(file, options);
    const child = spawn(exe, args, { cwd: options.cwd || path.dirname(file), windowsHide: true });
    let stdout = '';
    let stderr = '';
    const timer = setTimeout(() => {
      child.kill();
      reject(new Error('algocopy timed out after ' + (options.timeoutMs || 60000) + 'ms'));
    }, options.timeoutMs || 60000);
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

module.exports = { expandVariables, resolveIncludePaths, lookPath, resolveExecutable, findExecutable, buildArgs, runExpand, stats };
