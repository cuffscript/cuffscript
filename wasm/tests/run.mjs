// Runs every program of the test suite in the WebAssembly module, and tries the functions that it exports.
//   make wasm && node wasm/tests/run.mjs [folder of cuffscript.mjs]      # default: npm/dist
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath, pathToFileURL } from "node:url";

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "../..");
const dist = path.resolve(process.argv[2] ?? path.join(root, "npm/dist"));

// The module is built for pages and workers. It gets its bytes from here, so Node only has to look like a page.
globalThis.window ??= globalThis;
const { default: create } = await import(pathToFileURL(path.join(dist, "cuffscript.mjs")));
const code = await WebAssembly.compile(fs.readFileSync(path.join(dist, "cuffscript.wasm")));

// A module of its own for each program: one keeps its standard output and its files.
async function load(out) {
  const write = (line) => out.push(line);
  return create({
    print: write,
    printErr: write,
    stdin: () => null,
    instantiateWasm: (imports, done) => {
      WebAssembly.instantiate(code, imports).then((instance) => done(instance, code));
      return {};
    },
  });
}

const read = (file) => fs.readFileSync(file, "utf8").replaceAll("\r\n", "\n");
const files = (folder) =>
  fs.readdirSync(folder, { withFileTypes: true, recursive: true })
    .filter((entry) => entry.isFile())
    .map((entry) => path.join(entry.parentPath ?? entry.path, entry.name));
const failures = [];
let passed = 0;
let leftOut = 0;
const check = (name, good, detail = "") => (good ? passed++ : failures.push(`${name} ${detail}`));

async function runProgram(file) {
  const base = file.slice(0, -".cuff".length);
  const name = path.relative(root, file);
  if (fs.existsSync(`${base}.args`)) return leftOut++; // the module has no command line
  const out = [];
  const mod = await load(out);
  const folder = path.dirname(file);
  for (const each of files(folder)) {
    if (/\.expected(_code)?$/.test(each)) continue;
    const inside = `/work/${path.relative(folder, each).replaceAll("\\", "/")}`;
    mod.FS.mkdirTree(path.posix.dirname(inside));
    mod.FS.writeFile(inside, fs.readFileSync(each));
  }
  const result = mod.cuffRun(read(file), "/work", `/work/${path.basename(file)}`);
  if (fs.existsSync(`${base}.expected`)) {
    const printed = out.join("\n").trimEnd();
    check(name, result.success && printed === read(`${base}.expected`).trimEnd(), result.error || "prints something else");
    return;
  }
  const wanted = read(`${base}.expected_code`).trim();
  const exit = /^exit (\d+)$/.exec(wanted);
  const good = exit
    ? result.exited && result.exitStatus === Number(exit[1])
    : !result.success && result.error.split("\n")[0].includes(`[${wanted}]`);
  check(name, good, `wanted ${wanted}, got ${result.error || "success"}`);
}

async function tryFunctions() {
  const version = read(path.join(root, "VERSION.txt")).trim();
  const main = "use reader from .\nnumber score = 7\nprint(read_score())\n";
  const program = async (call) => {
    const out = [];
    const mod = await load(out);
    mod.FS.mkdirTree("/game");
    mod.FS.writeFile("/game/main.cuff", main);
    mod.FS.writeFile("/game/reader.cuff", "use main from .\nfunc read_score() do:\n    return main.score\nend\n");
    return { result: call(mod), out };
  };
  const named = await program((mod) => mod.cuffRun(main, "/game", "/game/main.cuff"));
  check("cuffRun with the program's file", named.result.success && named.out.join() === "7", named.result.error);
  const code = await program((mod) => mod.cuffBytecode(main, "/game", "/game/main.cuff"));
  check("cuffBytecode with the program's file", code.result.success && code.out.includes("7") && code.out.length > 3, code.result.error);
  const unnamed = await program((mod) => mod.cuffRun(main, "/game"));
  check("cuffRun without it runs the file as a module", unnamed.out.join() !== "7", "it is known all the same");

  const out = [];
  const mod = await load(out);
  check("cuffRun with two arguments", mod.cuffRun("print(1 + 1)", "/").success && out.join() === "2");
  check("cuffBytecode with two arguments", mod.cuffBytecode("print(3)", "/").success && out.includes("3"));
  check("cuffCheck", mod.cuffCheck("print(1)").success && mod.cuffCheck("number x = true").error.includes("E4-020"));
  check("cuffDump", mod.cuffDump("print(1)").success);
  check("cuffFormat", mod.cuffFormat("print( 1 )\n").text === "print(1)\n");
  check("cuffVersion", mod.cuffVersion() === version, `is ${mod.cuffVersion()}, VERSION.txt says ${version}`);
}

await tryFunctions();
const programs = ["tests/cases", "tests/errors", "examples"]
  .flatMap((folder) => files(path.join(root, folder)))
  .filter((file) => file.endsWith(".cuff") && ["expected", "expected_code"].some((end) => fs.existsSync(`${file.slice(0, -4)}${end}`)));
for (const file of programs) await runProgram(file);

for (const failure of failures) console.log(`FAIL: ${failure}`);
console.log(`${passed} passed, ${failures.length} failed, ${leftOut} left out (they need options of cuffc)`);
process.exitCode = failures.length || !programs.length ? 1 : 0;
