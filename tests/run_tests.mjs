// 回归测试：每个用例都必须通过三阶段验证。
//   ① 原始多文件题解能编译并运行
//   ② 展开后的单文件在相同选项下能编译
//   ③ 同一输入下两个可执行文件的输出完全相同
import { execFileSync, spawn, spawnSync } from "node:child_process";
import { cpSync, existsSync, mkdirSync, readFileSync, readdirSync, rmSync, statSync, utimesSync, writeFileSync } from "node:fs";
import { join, resolve } from "node:path";

const root = resolve(import.meta.dirname, "..");
const casesDir = join(root, "tests", "cases");
const workDir = join(root, "tests", "out");
const exe = join(root, "build", process.platform === "win32" ? "algocopy.exe" : "algocopy");
// g++ 路径：优先用显式设置的 GXX（CI 会传入 MSYS2 的绝对路径），否则交给 PATH。
// 这里不再写死开发者本机目录，换机器时不需要改脚本。
function findGxx() {
  if (process.env.GXX) return process.env.GXX;
  return "g++";
}
const gxx = findGxx();
// PCH 缓存默认是全局共享的（%LOCALAPPDATA%/AlgoCopy/pch，默认保留最近 6 条）。
// 回归若用它，既有被用户自己的记录挤掉的风险，也会因为命中别人的缓存而
// 时快时慢、时对时错。每个用例跑在自己的独立缓存目录里。
const pchRoot = join(workDir, "_pch");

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

// 把用例目录整个复制到目标目录，返回副本路径。
// watch 用例必须在副本上跑：就地改仓库里的源文件，被打断就会留下脏文件。
// 用 cpSync 递归复制：早先只挑 isFile() 的条目，带子目录的用例（如 t30/sub）
// 会被静默漏掉，副本看起来复制成功、实际少了内容。
function copyCaseDir(from, to) {
  rmSync(to, { recursive: true, force: true });
  cpSync(from, to, { recursive: true });
  return to;
}

// 把 case.json 里的 args 归一化：-I 的相对路径一律解析成基于仓库根的绝对路径。
// 回归脚本从不 chdir，node 的 cwd、工具的 cwd、--watch 子进程的 cwd 三者并不相同
// （watch 分支还会把子进程 cwd 换到 tests/out/<case>/<pid>），
// 相对 -I 会让同一条用例随调用位置时红时绿。
// 两种写法都要认：-Idir 与 -I dir。
function normalizeArgs(args) {
  const out = [];
  for (let i = 0; i < args.length; i += 1) {
    const a = args[i];
    const next = args[i + 1];
    if ((a === "-I" || a === "-D" || a === "-U") && next !== undefined && !next.startsWith("-")) {
      // 分离式：-I 要解析路径，-D/-U 原样带走。
      out.push(a, a === "-I" ? resolve(root, next) : next);
      i += 1;
    } else if (a.length > 2 && a.startsWith("-I")) {
      out.push("-I" + resolve(root, a.slice(2)));
    } else {
      out.push(a);
    }
  }
  return out;
}

// 从（已归一化的）args 里挑出编译器也该看到的选项：-I/-D/-U。
// 其余是工具自己的开关（--keep-conditions、--std=...），喂给 g++ 只会报未知参数。
// 三阶段验证的前提是「同一套编译选项」，只喂工具不喂编译器就不成立。
function compilerArgsFrom(args) {
  const out = [];
  for (let i = 0; i < args.length; i += 1) {
    const a = args[i];
    const next = args[i + 1];
    if ((a === "-I" || a === "-D" || a === "-U") && next !== undefined) {
      out.push(a, next);
      i += 1;
    } else if (a.length > 1 && (a.startsWith("-I") || a.startsWith("-D") || a.startsWith("-U"))) {
      out.push(a);
    }
  }
  return out;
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
  // 一次归一化，后面所有分支共用：负例、watch、正例都从这里取 args。
  const argList = normalizeArgs(config.args || []);
  const outDir = join(workDir, name);
  // 需要真实 CRLF 字节的用例：从 LF 源在输出目录里生成一份 CRLF 副本，
  // 避免 Git/编辑器的换行转换让用例失效。原始编译与展开都针对这份副本。
  let inputMain = main;
  if (config.crlf) {
    mkdirSync(outDir, { recursive: true });
    inputMain = join(outDir, "main-crlf.cpp");
    writeFileSync(inputMain, readFileSync(main, "utf8").replace(/\r\n/g, "\n").replace(/\n/g, "\r\n"));
  }
  const problems = [];
  // 每个用例独占一份 PCH 缓存，避免互相驱逐、也避免踩到用户自己的缓存。
  // 放在这里而不是正例分支里，是因为 --watch 用例同样要隔离：
  // 它的子进程会真的按 PCH 路径去建缓存，漏传就会写进 %LOCALAPPDATA%。
  const casePchDir = join(pchRoot, name);
  rmSync(casePchDir, { recursive: true, force: true });
  const pchEnv = { ...process.env, ALGOCOPY_PCH_DIR: casePchDir };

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
        [inputMain, ...outputArgs, "--std=" + std, ...defines.map((d) => "-D" + d), ...argList],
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
      const watch = config.watch;
      // 整个用例目录先复制到 tests/out/<case>/<pid>/ 再跑：
      //   - 不就地改仓库里的源文件，Ctrl+C / CI 超时打断也不会留下脏文件；
      //   - 副本是干净的，上一轮残留的 expanded.cpp 不会让等待条件立刻成立。
      //     曾经因为「不清产物 + 等文件存在」假通过：第二次跑回归时产物还在，
      //     改头文件发生在子进程首轮展开之前，首轮读到的本来就是新内容；
      //   - 目录名带 PID，同机并行跑两份回归不会互相覆盖。
      const copy = copyCaseDir(dir, join(outDir, String(process.pid)));
      const copyMain = join(copy, "main.cpp");
      const outFile = join(copy, "expanded.cpp");
      const extra = ["--std=" + std, ...defines.map((d) => "-D" + d), ...argList];
      const child = spawn(exe, [copyMain, "-o", outFile, ...extra, "--watch"], {
        cwd: copy,
        stdio: ["ignore", "ignore", "pipe"],
        env: pchEnv,
      });
      let log = "";
      child.stderr.on("data", (chunk) => { log += chunk; });
      try {
        // 等到首轮真的跑完（stderr 打出 watching），而不是等文件出现——
        // 文件可能是上一轮留下的，那样改动就跑到首轮展开前面去了。
        if (!(await waitFor(() => log.includes("watching "), 60000))) {
          problems.push("--watch never reported it started within 60s:\n" + log);
        } else if (!existsSync(outFile)) {
          problems.push("--watch reported start but wrote no output:\n" + log);
        } else {
          // 判定同时用两种断言：
          //   - expectBefore/expectAfter 是必须出现的文本，直接说明改了什么；
          //   - countOf 是可选的次数断言。只靠 includes 不够：新值可能本来就是
          //     旧值的一部分（旧 TAG "v0.1"、新 TAG "v0"），includes 会立刻判通过；
          //     而守卫缓存那条缺陷只体现在次数上（1 次 vs 2 次），文本根本不变。
          const countOf = (text, needle) => text.split(needle).length - 1;
          const countHolds = (text, want) =>
            !watch.countOf || countOf(text, watch.countOf.text) === want;
          const before = readFileSync(outFile, "utf8");
          // 首轮输出的必须是改之前的内容，否则「改后能看到新内容」证明不了任何事。
          // 例外是 t59 那种「文本不变、只有次数变」的用例：此时 expectBefore 与
          // expectAfter 相同，就不能要求首轮不含 expectAfter。
          const beforeOk = before.includes(watch.expectBefore) &&
                           (watch.expectAfter === watch.expectBefore ||
                            !before.includes(watch.expectAfter)) &&
                           countHolds(before, watch.countOf ? watch.countOf.before : 0);
          if (!beforeOk) {
            problems.push("first output is not the pre-edit state (expected " +
                          JSON.stringify(watch.expectBefore) + ", not " +
                          JSON.stringify(watch.expectAfter) +
                          (watch.countOf ? ", and " + watch.countOf.before + " occurrence(s) of " +
                                           JSON.stringify(watch.countOf.text) + " (got " +
                                           countOf(before, watch.countOf.text) + ")" : "") +
                          "), so the staleness check would be meaningless:\n" + before);
          } else {
            const header = join(copy, watch.editFile);
            // 同一份文件在 core.autocrlf=true 的检出里是 CRLF、在 CI 上可能是 LF，
            // 用例不能依赖检出的换行形式，先归一再做替换。
            const CRLF = new RegExp(String.fromCharCode(13) + String.fromCharCode(10), "g");
            const text = readFileSync(header, "utf8").replace(CRLF, String.fromCharCode(10));
            const replaced = text.replace(watch.replace, watch.with);
            if (replaced === text) {
              problems.push("case bug: " + JSON.stringify(watch.replace) + " does not occur in " +
                            watch.editFile + ", so nothing was edited");
            } else {
              writeFileSync(header, replaced);
              const ok = await waitFor(() => {
                if (!existsSync(outFile)) return false;
                const now = readFileSync(outFile, "utf8");
                return now.includes(watch.expectAfter) &&
                       countHolds(now, watch.countOf ? watch.countOf.after : 1);
              }, 90000);
              if (!ok) {
                problems.push("--watch did not pick up the header change (still stale after 90s):\n" +
                              "--- before ---\n" + before + "\n--- after ---\n" +
                              (existsSync(outFile) ? readFileSync(outFile, "utf8") : "<missing>") +
                              "\n--- log ---\n" + log);
              }
            }
          }
        }
      } finally {
        child.kill();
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
    // 用例写在 args 里的 -I/-D/-U 也要喂给 g++ 的两次编译：三阶段验证的前提是
    // 「同一套编译选项」，只给工具不给编译器的话，靠 -I 才找得到的头在阶段 ①
    // 就编译不过（t60 的 __has_include 就是这种形状），-U 更会让两版宏集不一致。
    const stdArgs = ["-std=" + std, ...defines.map((d) => "-D" + d), ...compilerArgsFrom(argList)];
    const err1 = compileOne([...stdArgs, "-o", origExe, inputMain], "stage 1 (original)");
    if (err1) problems.push(err1);

    // 展开。
    // 用例里的 verify 会让工具用本脚本同一个 g++ 复查自己的输出，
    // 这样该开关不依赖 PATH。
    const verifyArgs = config.verify ? ["--verify", "--verify-cmd", gxx] : [];
    const commonArgs = ["-o", expandedFile, "--std=" + std, ...defines.map((d) => "-D" + d), ...verifyArgs, ...argList];
    // 用例里的 stdin 走 --stdin 路径：同样的源码从 stdin 进来而不是作为文件参数，
    // 输出必须逐字节一致。
    const expandArgs = config.stdin ? ["--stdin", "--stdin-name", main, ...commonArgs] : [inputMain, ...commonArgs];
    // 用 spawnSync 而不是 run：即使展开成功也要拿到 stderr，
    // 条件编译的 warning 就写在那里。
    const expandRes = spawnSync(exe, expandArgs, {
      encoding: "utf8",
      input: config.stdin ? readFileSync(inputMain) : undefined,
      env: pchEnv,
    });
    if (config.stdin && expandRes.status === 0) {
      const viaFile = join(outDir, "expanded-file.cpp");
      const fileRes = spawnSync(exe, [inputMain, "-o", viaFile, "--std=" + std, ...defines.map((d) => "-D" + d), ...verifyArgs, ...argList], { encoding: "utf8" });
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
      // pchReuse：先等 PCH 缓存落地，再跑一次并比对输出。
      // PCH 是"只加速、不改输出"的层，因此热跑结果必须与冷跑逐字节相同。
      // 这里刻意等缓存文件出现再重跑，而不是无条件重跑：PCH 是在分离子进程里
      // 建的，抢跑会读到还没落盘的缓存，这条断言就测不到任何东西。
      if (config.pchReuse) {
        const firstOutput = readFileSync(expandedFile, "utf8");
        // PCH 被整体关掉时（ALGOCOPY_NO_PCH）永远不会有缓存落地，
        // 与其白等一分钟再报「超时」，不如直接指出前提不成立。
        if (process.env.ALGOCOPY_NO_PCH) {
          problems.push("pchReuse needs the PCH cache enabled, but ALGOCOPY_NO_PCH is set");
        }
        const deadline = Date.now() + (config.pchReuse.waitMs || 60000);
        const ready = () => {
          if (!existsSync(casePchDir)) return false;
          const files = readdirSync(casePchDir);
          // 要么出了 .pch（可用），要么出了 .fail（被明确否决）；
          // 后者对 t63 是正确结局，不能当成没就绪一直等下去。
          return files.some((f) => f.endsWith(".pch")) || files.some((f) => f.endsWith(".fail"));
        };
        while (!ready() && Date.now() < deadline && !process.env.ALGOCOPY_NO_PCH) {
          await new Promise((r) => setTimeout(r, 100));
        }
        if (!ready() && !process.env.ALGOCOPY_NO_PCH)
          problems.push("PCH cache never settled within the timeout: " + casePchDir);
        const pchFiles = existsSync(casePchDir) ? readdirSync(casePchDir) : [];
        const hasUsable = pchFiles.some((f) => f.endsWith(".pch"));
        if (config.pchReuse.expectUsable === false && hasUsable)
          problems.push("expected the prefix to be rejected, but a PCH was built: " + pchFiles.join(", "));
        if (config.pchReuse.expectUsable === true && !hasUsable)
          problems.push("expected a PCH to be built, but only got: " + (pchFiles.join(", ") || "<nothing>"));
        // expectFailReason：光看「没有 .pch」分不清两种结局——前缀被正确否决，
        // 还是 PCH 根本没跑起来（后者同样没有 .pch，却是什么都没验证）。
        // 要求 .fail 存在且写明否决理由，才算真的走到了拒绝分支。
        if (config.pchReuse.expectFailReason) {
          const failFile = pchFiles.find((f) => f.endsWith(".fail"));
          if (!failFile) {
            problems.push("expected a .fail marker explaining the rejection, but found: " +
                          (pchFiles.join(", ") || "<nothing>"));
          } else {
            const reason = readFileSync(join(casePchDir, failFile), "utf8");
            if (!reason.includes(config.pchReuse.expectFailReason))
              problems.push("the .fail marker does not explain the rejection (expected " +
                            JSON.stringify(config.pchReuse.expectFailReason) + "): " + reason);
          }
        }
        const warmFile = join(outDir, "expanded-warm.cpp");
        const warmCommon = ["-o", warmFile, "--std=" + std, ...defines.map((d) => "-D" + d), ...verifyArgs, ...argList];
        const warmArgs = config.stdin
          ? ["--stdin", "--stdin-name", main, ...warmCommon]
          : [inputMain, ...warmCommon];
        const warmRes = spawnSync(exe, warmArgs, {
          encoding: "utf8",
          input: config.stdin ? readFileSync(inputMain) : undefined,
          env: pchEnv,
        });
        if (warmRes.status !== 0) {
          problems.push("warm (post-PCH) expansion failed:\n" + String(warmRes.stderr || ""));
        } else if (readFileSync(warmFile, "utf8") !== firstOutput) {
          problems.push("warm run with PCH differs from the cold run:\n--- cold ---\n" +
                        firstOutput + "\n--- warm ---\n" + readFileSync(warmFile, "utf8"));
        } else {
          const errWarm = compileOne([...stdArgs, "-o", expExe, warmFile], "stage 2 (warm/expanded)");
          if (errWarm) problems.push(errWarm);
        }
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

// PCH 保留量专项检查：缓存只留两条时，不同的系统头前缀会互相驱逐，
// 用户在这些组合之间来回切换就永远吃不到缓存。这里在同一个缓存目录里
// 依次跑若干个开头不同的翻译单元，确认它们的前缀记录能同时活下来。
// 默认保留 6 条，所以探 4 条应当全部保留。
async function checkPchRetention() {
  const problems = [];
  const cacheDir = join(workDir, "_pch-retention");
  const dir = join(workDir, "_retention-src");
  rmSync(cacheDir, { recursive: true, force: true });
  rmSync(dir, { recursive: true, force: true });
  mkdirSync(dir, { recursive: true });
  // 四种不同的系统头前缀，对应真实使用中不同的库组合。
  const prefixes = [
    ["<bits/stdc++.h>"],
    ["<vector>", "<bits/stdc++.h>"],
    ["<bits/stdc++.h>", "<cstddef>"],
    ["<algorithm>", "<string>"],
  ];
  const files = prefixes.map((headers, i) => {
    const file = join(dir, "ret" + i + ".cpp");
    writeFileSync(file, headers.map((h) => "#include " + h).join("\n") +
                         "\nint main() { return 0; }\n");
    return file;
  });
  const env = { ...process.env, ALGOCOPY_PCH_DIR: cacheDir };
  delete env.ALGOCOPY_PCH_KEEP;
  const records = () => (existsSync(cacheDir) ? readdirSync(cacheDir) : [])
    .filter((f) => f.endsWith(".pch") || f.endsWith(".fail")).length;
  for (let i = 0; i < files.length; ++i) {
    const res = spawnSync(exe, [files[i]], { encoding: "utf8", env });
    if (res.status !== 0) {
      problems.push("retention: expanding " + files[i] + " failed: " + res.stderr);
    }
    // 等这条记录落盘再跑下一个，否则后一次运行看不到前一次刚建的缓存。
    const ready = await waitFor(() => records() >= i + 1, 60000);
    if (!ready) problems.push("retention: PCH record " + (i + 1) + " never settled in " + cacheDir);
  }
  const built = existsSync(cacheDir) ? readdirSync(cacheDir).filter((f) => f.endsWith(".pch")) : [];
  // 被淘汰说明保留量又变回了「两条」，这正是本检查要守住的回归。
  if (built.length < prefixes.length) {
    problems.push("PCH retention: expected at least " + prefixes.length +
                  " prefixes to coexist, only " + built.length + " survived (" +
                  (built.join(", ") || "<none>") + ")");
  }
  return problems;
}

const retentionProblems = await checkPchRetention();
let totalChecks = cases.length;
totalChecks += 1;
if (retentionProblems.length === 0) {
  passed += 1;
  console.log("PASS pch-retention");
} else {
  failures.push({ name: "pch-retention", problems: retentionProblems });
  console.log("FAIL pch-retention");
}

// PCH 并发专项检查：同一份冷缓存被多个进程同时请求时，只允许发生一次构建。
// 用子进程写出的 PCH 临时文件数来数构建次数——那是每次 clang 落盘 PCH 时
// 必然产生的中间文件，比 AC_PCH_DEBUG 更可靠（后者被重定向进 NUL）。
async function checkPchConcurrency(processCount = 8) {
  const problems = [];
  const cacheDir = join(workDir, "_pch-concurrency");
  rmSync(cacheDir, { recursive: true, force: true });
  mkdirSync(cacheDir, { recursive: true });
  const main = join(casesDir, "t18", "main.cpp");
  const env = { ...process.env, ALGOCOPY_PCH_DIR: cacheDir };
  delete env.ALGOCOPY_PCH_KEEP;
  const tmpSeen = new Set();
  const children = [];
  for (let i = 0; i < processCount; ++i) {
    const out = join(workDir, "_concurrency_" + i + ".cpp");
    children.push(spawn(exe, [main, "-o", out], { env, stdio: "ignore" }));
  }
  // 边跑边采样：临时文件可能在构建结束时就消失，只在最后统计会漏。
  const deadline = Date.now() + 180000;
  while (Date.now() < deadline) {
    if (existsSync(cacheDir)) {
      for (const name of readdirSync(cacheDir)) if (name.includes(".tmp")) tmpSeen.add(name);
    }
    if (children.every((child) => child.exitCode !== null)) break;
    await new Promise((r) => setTimeout(r, 40));
  }
  // 不 kill：父进程正常退出后，它 spawn 的 PCH 子进程还会继续构建。
  // 提前杀掉会把锁留在缓存目录里，那条断言就测不到真实行为。
  if (!children.every((child) => child.exitCode !== null)) {
    problems.push("PCH concurrency: some expansions did not finish within the timeout");
    for (const child of children) child.kill();
  }
  // 等后台构建把 .pch 落盘、放锁。
  const lockGone = () => {
    const files = existsSync(cacheDir) ? readdirSync(cacheDir) : [];
    return !files.some((f) => f.endsWith(".lock") || f.endsWith(".job"));
  };
  const settled = await waitFor(lockGone, 120000);
  if (!settled) {
    problems.push("PCH concurrency: the background build did not release its lock within the timeout");
  }
  if (existsSync(cacheDir)) {
    for (const name of readdirSync(cacheDir)) if (name.includes(".tmp")) tmpSeen.add(name);
  }
  const builds = tmpSeen.size;
  if (builds !== 1) {
    problems.push("PCH concurrency: " + processCount + " processes triggered " + builds +
                  " builds, expected exactly 1 (" + [...tmpSeen].join(", ") + ")");
  }
  const leftovers = existsSync(cacheDir)
    ? readdirSync(cacheDir).filter((f) => f.endsWith(".lock") || f.endsWith(".job"))
    : [];
  if (leftovers.length > 0) {
    problems.push("PCH concurrency: leftover lock/job files after the run: " + leftovers.join(", "));
  }
  return problems;
}

// 残留锁回收：构建进程被强杀会留下 .lock，若无人接管，该 key 的 PCH
// 就再也建不起来，而且全程静默。这里真建一份缓存、把锁换成「持有者早已
// 退出」的样子、并删掉 .pch，确认下一次运行能重新建出来。
async function checkStaleLockRecovery() {
  const problems = [];
  const cacheDir = join(workDir, "_pch-stale-lock");
  rmSync(cacheDir, { recursive: true, force: true });
  mkdirSync(cacheDir, { recursive: true });
  const probe = join(workDir, "_stale_probe.cpp");
  // 探针只 include 一个编译器内置头，不依赖 libstdc++ 的搜索路径；
  // 放在 workDir 下而不是系统临时目录，避免 -I 相对路径的解析差异。
  writeFileSync(probe, "#include <stddef.h>\nint main() { return 0; }\n");
  const env = { ...process.env, ALGOCOPY_PCH_DIR: cacheDir };
  const hasPch = () => existsSync(cacheDir) && readdirSync(cacheDir).some((f) => f.endsWith(".pch"));
  spawnSync(exe, [probe], { encoding: "utf8", env });
  const first = await waitFor(hasPch, 60000);
  if (!first) {
    problems.push("stale lock: the baseline PCH never appeared, cannot test recovery");
    return problems;
  }
  // 把缓存删掉，换成一把属于已退出进程的锁——这正是「构建者被强杀」的残留状态。
  const stem = readdirSync(cacheDir).find((f) => f.endsWith(".pch")).replace(/\.pch$/, "");
  for (const ext of [".pch", ".entered"]) rmSync(join(cacheDir, stem + ext), { force: true });
  writeFileSync(join(cacheDir, stem + ".lock"), "999999 1\n");
  spawnSync(exe, [probe], { encoding: "utf8", env });
  const recovered = await waitFor(hasPch, 90000);
  if (!recovered) {
    problems.push("stale lock: a lock left by a dead process permanently disabled PCH for that key");
  }
  return problems;
}

const concurrencyProblems = await checkPchConcurrency();
totalChecks += 1;
if (concurrencyProblems.length === 0) {
  passed += 1;
  console.log("PASS pch-concurrency");
} else {
  failures.push({ name: "pch-concurrency", problems: concurrencyProblems });
  console.log("FAIL pch-concurrency");
}

const staleProblems = await checkStaleLockRecovery();
totalChecks += 1;
if (staleProblems.length === 0) {
  passed += 1;
  console.log("PASS pch-stale-lock");
} else {
  failures.push({ name: "pch-stale-lock", problems: staleProblems });
  console.log("FAIL pch-stale-lock");
}

// 陈旧临时文件回收：构建被强杀会留下 18MB 的 <key>.tmp-<随机>.<pid>.tmp。
// 这类文件既不占保留量、也不被 pch-concurrency 的「残留 .lock/.job」断言覆盖，
// 会一直堆积；更糟的是它们骗过了 ALGOCOPY_PCH_KEEP 想守的磁盘预算。
async function checkStaleTempCleanup() {
  const problems = [];
  const cacheDir = join(workDir, "_pch-temp-cleanup");
  rmSync(cacheDir, { recursive: true, force: true });
  mkdirSync(cacheDir, { recursive: true });
  // 两种真实形态都要覆盖：clang 写的是「.tmp-<随机>.<pid>.tmp」，
  // 而我们自己的构建用「.tmp.<pid>」。按字面找 ".tmp." 会漏掉前者。
  const stale = [
    "aabbccdd11223344.tmp-2a14c29f.11496.tmp",
    "aabbccdd11223344.tmp.99999",
  ];
  const old = new Date(Date.now() - 2 * 60 * 60 * 1000);
  for (const name of stale) {
    const file = join(cacheDir, name);
    writeFileSync(file, "stale");
    utimesSync(file, old, old);
  }
  const probe = join(workDir, "_temp_probe.cpp");
  writeFileSync(probe, "#include <stddef.h>\nint main() { return 0; }\n");
  const env = { ...process.env, ALGOCOPY_PCH_DIR: cacheDir };
  spawnSync(exe, [probe], { encoding: "utf8", env });
  const hasPch = () => existsSync(cacheDir) && readdirSync(cacheDir).some((f) => f.endsWith(".pch"));
  const built = await waitFor(hasPch, 60000);
  if (!built) {
    problems.push("stale temp: the baseline PCH never appeared, cannot test cleanup");
    return problems;
  }
  const survived = readdirSync(cacheDir).filter((f) => f.includes(".tmp"));
  if (survived.length > 0) {
    problems.push("stale temp: pruneCache did not reclaim leftover temp files: " +
                  survived.join(", "));
  }
  return problems;
}

const tempCleanupProblems = await checkStaleTempCleanup();
totalChecks += 1;
if (tempCleanupProblems.length === 0) {
  passed += 1;
  console.log("PASS pch-temp-cleanup");
} else {
  failures.push({ name: "pch-temp-cleanup", problems: tempCleanupProblems });
  console.log("FAIL pch-temp-cleanup");
}

// --verify-isolated：不带任何 -I 再编译一次。正常（输出已内联所有用户头）时应通过，
// 且确实调用了编译器；缺少编译器时必须明确失败而不是静默通过。
async function checkVerifyIsolated() {
  const problems = [];
  const main = join(casesDir, "t14", "main.cpp");
  const okOut = join(workDir, "_verify_isolated.cpp");
  const ok = spawnSync(exe, [main, "-o", okOut, "--verify-isolated", "--verify-cmd", gxx],
    { encoding: "utf8" });
  if (ok.status !== 0) {
    problems.push("--verify-isolated rejected a self-contained output:\n" + String(ok.stderr || ""));
  } else if (!existsSync(okOut)) {
    problems.push("--verify-isolated passed but wrote no output");
  }
  const noCc = spawnSync(exe, [main, "-o", join(workDir, "_verify_isolated2.cpp"),
    "--verify-isolated", "--verify-cmd", "definitely-not-a-compiler-xyz"], { encoding: "utf8" });
  if (noCc.status === 0) {
    problems.push("--verify-isolated passed without a working compiler");
  } else if (!String(noCc.stderr || "").includes("verify")) {
    problems.push("missing verify diagnostic when the compiler is absent:\n" + String(noCc.stderr || ""));
  }
  return problems;
}

const verifyIsolatedProblems = await checkVerifyIsolated();
totalChecks += 1;
if (verifyIsolatedProblems.length === 0) {
  passed += 1;
  console.log("PASS verify-isolated");
} else {
  failures.push({ name: "verify-isolated", problems: verifyIsolatedProblems });
  console.log("FAIL verify-isolated");
}

for (const failure of failures) {
  console.log("");
  console.log("=== " + failure.name);
  for (const problem of failure.problems) console.log(problem);
}

console.log("");
console.log(passed + "/" + totalChecks + " cases passed");
process.exit(failures.length === 0 ? 0 : 1);
