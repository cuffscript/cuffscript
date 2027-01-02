export interface RunOutcome {
  success: boolean;
  error: string;
  // The program called exit(): it ended there with `exitStatus` (0 to 255). `success` is true and `error` empty.
  exited: boolean;
  exitStatus: number;
}

export interface FormatOutcome {
  success: boolean;
  // The formatted source; empty when `success` is false.
  text: string;
  // Why the source was not formatted (a syntax error with its source line, or a failed check); empty on success.
  error: string;
}

export interface CuffScriptFS {
  mkdirTree(path: string): void;
  writeFile(path: string, data: string | Uint8Array): void;
  readdir(path: string): string[];
  stat(path: string): { mode: number };
  isDir(mode: number): boolean;
  unlink(path: string): void;
  rmdir(path: string): void;
  analyzePath(path: string): { exists: boolean };
}

export interface CuffScriptModule {
  // Parses and executes CuffScript source. `scriptDir` is the virtual-FS
  // directory used to resolve `use <name> from <path>` imports. `scriptFile`
  // is the virtual-FS path of the file that `source` was read from: a module
  // that uses that file then reads the variables of the running program.
  // Without it, the file would be run again as a module.
  cuffRun(source: string, scriptDir: string, scriptFile?: string): RunOutcome;
  // Looks `source` through for mistakes, as cuffRun does before the program starts, and does not run it.
  cuffCheck(source: string): RunOutcome;
  // Parses `source` only and writes a token/AST dump through `print`.
  cuffDump(source: string): RunOutcome;
  // Runs the script and writes each piece of bytecode through `print` as it is compiled, as `cuffc --bytecode` does.
  cuffBytecode(source: string, scriptDir: string, scriptFile?: string): RunOutcome;
  // Formats the source as cufffmt does, with the same checks. Nothing is run and nothing is printed.
  cuffFormat(source: string): FormatOutcome;
  // The version of the engine in this module, such as "6.11.0"; the same as the package's own version.
  cuffVersion(): string;
  // Emscripten's virtual filesystem (MEMFS). Available because the module
  // is built with FORCE_FILESYSTEM=1 — use it to mount multi-file projects
  // before calling cuffRun/cuffDump/cuffBytecode.
  FS: CuffScriptFS;
}

export interface CuffScriptModuleConfig {
  // Called once per line written to stdout (i.e. once per print()).
  print?: (text: string) => void;
  // Called once per line written to stderr.
  printErr?: (text: string) => void;
  // Called once per byte read from stdin (i.e. by input()). Return the next
  // byte (0-255), or null/undefined at end of input.
  stdin?: () => number | null | undefined;
  // Override where the .wasm binary is fetched from, e.g. for a custom CDN.
  locateFile?: (path: string, scriptDirectory: string) => string;
}

export default function createCuffScriptModule(
  config?: CuffScriptModuleConfig,
): Promise<CuffScriptModule>;
