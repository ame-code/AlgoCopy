// 回归测试：每个用例都必须通过三阶段验证。
//   ① 原始多文件题解能编译并运行
//   ② 展开后的单文件在相同选项下能编译
//   ③ 同一输入下两个可执行文件的输出完全相同
import { execFileSync, spawn, spawnSync } from "node:child_process";
import { copyFileSync, existsSync, mkdirSync, readFileSync, readdirSync, rmSync, statSync, writeFileSync } from "node:fs";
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

// --watch 用例要跑一个常驻子进程：改文件、等它重建、再比对输出。
// 轮询等待直到条件成立或超时，避免用固定 sleep 拖慢整个回归。
async function waitFor(predicate, timeoutMs, intervalMs = 100) {
  const deadline = Date.now() + timeoutMs;
  for (;;) {
    if (predicate()) return true;
    if (Date.now() > deadline) return false;
    await new Promise((r) => setTimeout(r, intervalMs));
  }
}

// 展开一次、拿到输出文本。watch 用例要对比「改文件前后的输出」，所以单独抽出来。
function expandOnce(main, extraArgs, outFile) {
  rmSync(outFile, { force: true });
  const res = spawnSync(exe, [main, "-o", outFile, ...extraArgs], { encoding: "utf8" });
  return { status: res.status, stderr: res.stderr || "", body: existsSync(outFile) ? readFileSync(outFile, "utf8") : "" };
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
      // 负例：展开必须失败并给出诊断，绝不能静默成功。
      // 先清掉可能残留的旧产物，否则「失败却写了输出」的检查会受上一轮影响。
      mkdirSync(outDir, { recursive: true });
      rmSync(join(outDir, "expanded.cpp"), { force: true });
      // omitOutput：用例本身要验证「缺少 -o 就报错」这类情况，不能替它补 -o。
      const outputArgs = config.omitOutput ? [] : ["-o", join(outDir, "expanded.cpp")];
      const res = spawnSync(
        exe,
        [main, ...outputArgs, "--std=" + std, ...defines.map((d) => "-D" + d), ...(config.args || [])],
        { encoding: "utf8", timeout: config.timeoutMs || 30000 },
      );
      if (res.status === 0) problems.push("expected a nonzero exit code");
      const wanted = Array.isArray(expectError) ? expectError : [expectError];
      for (const want of wanted) {
        if (!String(res.stderr).includes(want))
          problems.push("missing diagnostic '" + want + "' in:\n" + res.stderr);
      }
      if (!config.omitOutput && existsSync(join(outDir, "expanded.cpp")))
        problems.push("wrote output for a failing input");
      if (problems.length === 0) {
        passed += 1;
        console.log("PASS " + name);
      } else {
        failures.push({ name, problems });
        console.log("FAIL " + name);
      }
      continue;
    }
    // watch 用例：起一个常驻 --watch，改头文件，确认输出真的跟着更新。
    // 它不是三阶段验证的替代品，只补「同一进程反复展开」这条路径。
    if (config.watch) {
      mkdirSync(outDir, { recursive: true });
      const outFile = join(outDir, "expanded.cpp");
      const extra = ["--std=" + std, ...defines.map((d) => "-D" + d), ...(config.args || [])];
      const child = spawn(exe, [main, "-o", outFile, ...extra, "--watch"], {
        cwd: dir,
        stdio: ["ignore", "ignore", "pipe"],
      });
      let log = "";
      let headerBackup = null;
      child.stderr.on("data", (chunk) => { log += chunk; });
      try {
        if (!(await waitFor(() => existsSync(outFile), 60000))) {
          problems.push("--watch produced no output within 60s:\n" + log);
        } else {
          const before = readFileSync(outFile, "utf8");
          const header = join(dir, config.watch.editFile);
          // 用例目录里的源文件属于仓库内容，改完必须还原，否则回归会把工作区弄脏。
          headerBackup = { path: header, text: readFileSync(header, "utf8") };
          // 改头文件后必须看到新内容；看不到说明读的是缓存。
          const marker = "watch-marker-" + Date.now();
          writeFileSync(header, headerBackup.text.replace(config.watch.replace, config.watch.with + marker));
          const ok = await waitFor(() => {
            if (!existsSync(outFile)) return false;
            return readFileSync(outFile, "utf8").includes(marker);
          }, 90000);
          if (!ok) {
            problems.push("--watch did not pick up the header change (still stale after 90s):\n" +
                          "--- before ---\n" + before + "\n--- after ---\n" +
                          (existsSync(outFile) ? readFileSync(outFile, "utf8") : "<missing>") + "\n--- log ---\n" + log);
          }
        }
      } finally {
        child.kill();
        if (headerBackup !== null) writeFileSync(headerBackup.path, headerBackup.text);
      }
      if (problems.length === 0) {
        passed += 1;
        console.log("PASS " + name);
      } else {
        failures.push({ name, problems });
        console.log("FAIL " + name);
      }
      continue;
    }
    // 阶段 ①：编译原始多文件代码。
    // 可执行文件统一放到 ASCII 目录下：MinGW 的 ld 无法在含非 ASCII 字符的路径
    // 创建输出文件，否则「中文目录」用例会因为与本工具无关的原因失败。
    const buildDir = join(workDir, "_exe");
    const exeKey = name.replace(/[^A-Za-z0-9_.-]/g, "_");
    const origExe = join(buildDir, exeKey + "-orig.exe");
    const expandedFile = join(outDir, "expanded.cpp");
    const expExe = join(buildDir, exeKey + "-expanded.exe");
    mkdirSync(outDir, { recursive: true });
    mkdirSync(buildDir, { recursive: true });
    const stdArgs = ["-std=" + std, ...defines.map((d) => "-D" + d)];
    const err1 = compileOne([...stdArgs, "-o", origExe, main], "stage 1 (original)");
    if (err1) problems.push(err1);

    // 展开。
    // 用例里的 verify 会让工具用本脚本同一个 g++ 复查自己的输出，
    // 这样该开关不依赖 PATH。
    const verifyArgs = config.verify ? ["--verify", "--verify-cmd", gxx] : [];
    const commonArgs = ["-o", expandedFile, "--std=" + std, ...defines.map((d) => "-D" + d), ...verifyArgs, ...(config.args || [])];
    // 用例里的 stdin 走 --stdin 路径：同样的源码从 stdin 进来而不是作为文件参数，
    // 输出必须逐字节一致。
    const expandArgs = config.stdin ? ["--stdin", "--stdin-name", main, ...commonArgs] : [main, ...commonArgs];
    // 用 spawnSync 而不是 run：即使展开成功也要拿到 stderr，
    // 条件编译的 warning 就写在那里。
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
    // expectStderr：正例也要检查 stderr（--stats-json 之类只往 stderr 写信息的开关）。
    for (const want of config.expectStderr || [])
      if (!expandStderr.includes(want))
        problems.push("missing stderr text '" + want + "' in:\n" + expandStderr);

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
      // 阶段 ③：同一输入必须产生同样的输出。
      if (!err1 && !err2) {
        // 用例声明了 inputs 就逐个跑（相当于随机构造数据对拍），
        // 否则读 input.txt，两者都没有就喂空输入。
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
