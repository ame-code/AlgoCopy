// Regression harness: every case must pass three stages.
//   1. the original multi-file solution compiles and runs
//   2. the expanded single file compiles with the same options
//   3. both binaries produce the same output for the same input
import { execFileSync, spawnSync } from "node:child_process";
import { existsSync, readFileSync, readdirSync, statSync } from "node:fs";
import { join, resolve } from "node:path";

const root = resolve(import.meta.dirname, "..");
const casesDir = join(root, "tests", "cases");
const workDir = join(root, "tests", "out");
const exe = join(root, "build", "algocopy.exe");
const gxx = process.env.GXX || "D:/mingw64/cur/bin/g++.exe";

function run(cmd, args, options = {}) {
  return execFileSync(cmd, args, { encoding: "utf8", stdio: ["pipe", "pipe", "pipe"], ...options });
}

function compileOne(args, label) {
  try {
    run(gxx, args);
    return null;
  } catch (err) {
    return label + " failed:\n" + String(err.stderr || err.message);
  }
}

const cases = readdirSync(casesDir).filter((name) => statSync(join(casesDir, name)).isDirectory()).sort();
let passed = 0;
const failures = [];

for (const name of cases) {
  const dir = join(casesDir, name);
  const main = join(dir, "main.cpp");
  if (!existsSync(main)) continue;
  const configPath = join(dir, "case.json");
  const config = existsSync(configPath) ? JSON.parse(readFileSync(configPath, "utf8")) : {};
  const std = config.std || "c++17";
  const expectError = config.expectError || null;
  const expectWarning = config.expectWarning || null;
  const defines = config.defines || [];
  const outDir = join(workDir, name);
  const problems = [];

  try {
    if (expectError) {
      // Negative case: expansion must fail with a diagnostic, never silently.
      const res = spawnSync(exe, [main, "-o", join(outDir, "expanded.cpp"), "--std=" + std], {
        encoding: "utf8",
      });
      if (res.status === 0) problems.push("expected a nonzero exit code");
      const wanted = Array.isArray(expectError) ? expectError : [expectError];
      for (const want of wanted) {
        if (!String(res.stderr).includes(want))
          problems.push("missing diagnostic '" + want + "' in:\n" + res.stderr);
      }
      if (existsSync(join(outDir, "expanded.cpp"))) problems.push("wrote output for a failing input");
      if (problems.length === 0) {
        passed += 1;
        console.log("PASS " + name);
      } else {
        failures.push({ name, problems });
        console.log("FAIL " + name);
      }
      continue;
    }
    // stage 1: original sources
    // Executables go under an ASCII directory name: MinGW ld cannot create an
    // output file whose path holds non-ASCII characters, which would fail a
    // Chinese-path case for reasons unrelated to this tool.
    const buildDir = join(workDir, "_exe");
    const exeKey = name.replace(/[^A-Za-z0-9_.-]/g, "_");
    const origExe = join(buildDir, exeKey + "-orig.exe");
    const expandedFile = join(outDir, "expanded.cpp");
    const expExe = join(buildDir, exeKey + "-expanded.exe");
    const mk = await import("node:fs");
    mk.mkdirSync(outDir, { recursive: true });
    mk.mkdirSync(buildDir, { recursive: true });
    const stdArgs = ["-std=" + std, ...defines.map((d) => "-D" + d)];
    const err1 = compileOne([...stdArgs, "-o", origExe, main], "stage 1 (original)");
    if (err1) problems.push(err1);

    // expand
    // config.verify makes the tool re-check its own output with the same g++
    // the harness uses, so the flag never depends on PATH.
    const verifyArgs = config.verify ? ["--verify", "--verify-cmd", gxx] : [];
    const commonArgs = ["-o", expandedFile, "--std=" + std, ...defines.map((d) => "-D" + d), ...verifyArgs, ...(config.args || [])];
    // config.stdin exercises the "--stdin" path: the same source arrives on stdin
    // instead of as a file argument, and must produce byte-identical output.
    const expandArgs = config.stdin ? ["--stdin", "--stdin-name", main, ...commonArgs] : [main, ...commonArgs];
    // spawnSync (not run) so a successful expansion still exposes stderr,
    // which is where conditional warnings are reported.
    const expandRes = spawnSync(exe, expandArgs, {
      encoding: "utf8",
      input: config.stdin ? readFileSync(main) : undefined,
    });
    if (config.stdin && expandRes.status === 0) {
      const viaFile = join(outDir, "expanded-file.cpp");
      const fileRes = spawnSync(exe, [main, "-o", viaFile, "--std=" + std, ...defines.map((d) => "-D" + d), ...verifyArgs, ...(config.args || [])], { encoding: "utf8" });
      if (fileRes.status !== 0) problems.push("file-mode expansion failed:\n" + fileRes.stderr);
      else if (existsSync(viaFile) && existsSync(expandedFile)) {
        if (readFileSync(viaFile, "utf8") !== readFileSync(expandedFile, "utf8"))
          problems.push("--stdin output differs from file-mode output");
      }
    }
    const expandStderr = String(expandRes.stderr || "");
    if (expandRes.status !== 0) problems.push("expansion failed:\n" + expandStderr);
    if (expectWarning && !expandStderr.includes(expectWarning))
      problems.push("missing warning '" + expectWarning + "' in:\n" + expandStderr);

    if (existsSync(expandedFile)) {
      const text = readFileSync(expandedFile, "utf8");
      for (const line of text.split("\n")) {
        if (/^\s*#\s*include\s*"/.test(line)) problems.push("user include left in output: " + line.trim());
      }
      for (const want of config.mustContain || [])
        if (!text.includes(want)) problems.push("output is missing: " + want);
      for (const banned of config.mustNotContain || [])
        if (text.includes(banned)) problems.push("output still contains: " + banned);
      for (const item of config.countOf || []) {
        const count = text.split(item.text).length - 1;
        if (count !== item.count)
          problems.push("expected " + item.count + " occurrence(s) of " + item.text + ", found " + count);
      }
      const err2 = compileOne([...stdArgs, "-o", expExe, expandedFile], "stage 2 (expanded)");
      if (err2) problems.push(err2);
      // stage 3: same input, same output
      if (!err1 && !err2) {
        // Several inputs when the case declares them (random-data style check),
        // otherwise input.txt or an empty stdin.
        const inputPath = join(dir, "input.txt");
        const inputs = Array.isArray(config.inputs)
          ? config.inputs
          : [existsSync(inputPath) ? readFileSync(inputPath) : ""];
        for (const input of inputs) {
          const a = spawnSync(origExe, [], { input, encoding: "utf8" });
          const b = spawnSync(expExe, [], { input, encoding: "utf8" });
          if (a.stdout === b.stdout && a.status === b.status) continue;
          problems.push("output mismatch for input " + JSON.stringify(input) +
                        " (exit " + a.status + " vs " + b.status + "):\n--- original ---\n" + a.stdout +
                        "\n--- expanded ---\n" + b.stdout);
          break;
        }
      }
    }
  } catch (err) {
    problems.push("harness error: " + String(err.stack || err));
  }

  if (problems.length === 0) {
    passed += 1;
    console.log("PASS " + name);
  } else {
    failures.push({ name, problems });
    console.log("FAIL " + name);
  }
}

for (const failure of failures) {
  console.log("");
  console.log("=== " + failure.name);
  for (const problem of failure.problems) console.log(problem);
}

console.log("");
console.log(passed + "/" + cases.length + " cases passed");
process.exit(failures.length === 0 ? 0 : 1);
