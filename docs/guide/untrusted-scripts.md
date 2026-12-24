# Running untrusted scripts

For anyone who runs scripts written by someone else: a web service that takes programs from its users, a game that loads mods, or you, with a file from the internet.

The engine is built so that a script can fail without taking its host down with it. Nesting, recursion, the size of values and the work of a pattern
are all bounded, and passing a bound is an ordinary error. What a script may *use* is another matter: the network and the files beside it are open by default, and there is no limit on time.
Those are yours to decide.

## The short version

On the command line:

```sh
cuffc --no-network --no-filesystem --max-steps 10000000 --timeout 5000 script.cuff
```

In a C++ host:

```cpp
cuff::Engine::Options options;
options.networkEnabled = false;
options.filesystemEnabled = false;
options.maxSteps = 10000000;
options.timeoutMs = 5000;
cuff::Engine engine(options);
```

Then limit the memory and the processor time of the whole process with what your operating system or container offers. The engine does not count its total memory.

Switch a library back on only for scripts that need it, after reading its section below. In a browser, where the WebAssembly module has no such options, run the module in a Web Worker that you can
[terminate](embedding.md#webassembly-and-npm).

## Time and memory

- **There is no budget unless you set one.** `--max-steps` counts loop iterations and calls of the script's own functions, and `--timeout` measures the time. A script cannot catch the error of either.
- **The time is looked at between steps,** so one long call of a library function can overrun it: [`hash_pbkdf2_sha256`](../reference/dlc/hash.md#what-this-library-does-not-do) runs to its end, for seconds at the most rounds it allows, and so does sorting or splitting a value of many megabytes. For a hard limit, limit the process.
- **Reading the program comes before the clock starts.** The time it takes grows with the length of the program, which the [size limit](../reference/limits.md) of a source file bounds. Refuse a script that is longer than you expect.
- **One process that runs many scripts** shares two things among them. The table of identifier names grows with every new name and never shrinks, so start a fresh process from time to time. And [`DLC:random`](../reference/dlc/random.md) is one
  generator for the process: one script can set the sequence that another one gets.

## Files

[`DLC:filesystem`](../reference/dlc/filesystem.md) and `use ... from` reach one folder and what is in it: the script's own, or the one given with `--root` or `Options::rootDir`. An absolute path, a `../` that
climbs out and a link that leads out are refused: `E5-008`, or `E5-006` for a module.

- **Everything inside that folder can be read, changed and deleted,** a `.env` file too. Give a script a folder of its own, with nothing else in it.
- **`--allow-read` and `--allow-write` open [other folders](../reference/dlc/filesystem.md#files-outside-the-folder).** Give the narrowest one that does, a single file if that is enough, and `--allow-read` unless the script has to change something.
- **`--no-filesystem` leaves modules working.** `use ... from` still reads `.cuff` files in the folder.
- **Deleting is final.** There is no trash and no undo.
- **There is no limit on how much is written.** Use a disk quota or a volume of a fixed size.
- **Another process must not be able to write there.** A path is checked and then opened; a program that puts a symbolic link in its place between the two could lead the script out. A script cannot make links itself.

## Network

[`DLC:network`](../reference/dlc/network.md) is on by default, because that is what makes it useful in a script you wrote yourself.

- **A script can send anything it can read to any public address,** and there is no list of allowed hosts. If you need one, put a filtering proxy or a firewall in front of the process.
- **Private addresses are blocked:** this machine, the local network, and the address where a cloud machine answers for its credentials. The [network reference](../reference/dlc/network.md#errors) lists them. The check is made on
  the resolved address, right before connecting and again at each redirect. It narrows the risk and does not remove it: a name that changes its address at the right moment (DNS rebinding) is not something it is built to stop.
- **`--allow-private-network` turns that check off.** A script can then use every method and nearly every header on your internal services, so it can change and delete as well as read. Use it only for scripts you trust.
- **Nothing is encrypted.** There is no TLS, so whatever a script sends can be read on the way.
- **One response is bounded** in size and time; the number of requests is bounded only by the budget.

## Hardware

[`DLC:hardware`](../reference/dlc/hardware.md) reaches nothing until a host gives it a part of the device. The engine checks that a number is in range, and cannot know what a pin is wired to: give only the parts that are safe to
drive, and check the rest in your own functions.

## If you find a way out

A script that gets past any of this is a vulnerability. Report it as the [security policy](../../SECURITY.md) says.
