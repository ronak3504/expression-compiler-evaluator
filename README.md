# Expression Compiler & Evaluator

`exprc` compiles expressions to bytecode and runs them on a small stack VM. It is written in C++17
with no dependencies, and includes an optional web UI that needs only Python 3.

```
source -> lexer -> parser -> type checker -> optimizer -> bytecode compiler -> VM
```

## Build

Requires GCC or Clang with C++17 (it uses overflow builtins, so not MSVC) and a POSIX-like system.

```sh
make                # builds ./exprc
make test           # unit tests, then CLI and web server tests (needs Python 3)
make -j2 test-asan  # the same tests under AddressSanitizer and UBSan
make clean
```

Or with CMake:

```sh
cmake -B build-cmake && cmake --build build-cmake && ctest --test-dir build-cmake
```

## Command line

```sh
./exprc '1 + 2 * 3'                                # 7
./exprc --var x=4 --var ok=true 'ok ? x * 2 : 0'   # 8
./exprc -- '-5 + 3'                                # -- before a leading minus
./exprc --dump --profile --var x=4 'x * 1 + 2 * 3' # AST and bytecode before/after, timings
./exprc --batch examples/demo.expr --var x=7       # one expression per line
./exprc --json '1 + 2'                             # full report as JSON
./exprc                                            # REPL; type :help
```

`./exprc --help` lists every option. The exit status is 0 on success, 1 if an expression failed and
2 on bad usage. With `--batch --json`, each expression produces one JSON object per line.

Errors point at the code that caused them:

```
error[type]: operator '<' needs two numbers, got bool and int
  --> 1:1
 1 | 1 < x < 10
   | ^^^^^^^^^^
   = hint: comparisons do not chain; write a < b && b < c
```

## Web UI

```sh
make web            # or: python3 web/server.py --port 8000
```

Open <http://127.0.0.1:8000>. The page shows the syntax tree and a bytecode diff before and after
optimization, along with diagnostics, the rewrites applied and a profile. `web/server.py` runs
`./exprc --json` for each request and listens on localhost only by default.

## Language

```
let r = 2.5; let area = 3.14159 * r * r; area > limit ? area : limit
```

| Precedence (loosest first) | Operators | Operands |
| --- | --- | --- |
| 1 | `c ? a : b` (right-associative) | `c` is a bool |
| 2 | `\|\|` (short-circuits) | bool |
| 3 | `&&` (short-circuits) | bool |
| 4 | `==` `!=` | two numbers or two bools |
| 5 | `<` `<=` `>` `>=` | numbers |
| 6 | `+` `-` | numbers |
| 7 | `*` `/` `%` | numbers |
| 8 | unary `-` `!` | number, bool |

- Types are `int` (64-bit), `float` (double) and `bool`. An int mixed with a float is promoted;
  nothing else converts implicitly.
- Integer overflow and integer division by zero are runtime errors. Integer division truncates
  toward zero. Float arithmetic follows IEEE 754, so `1.0 / 0` is `inf`.
- `let` bindings come first and cannot be reassigned, but may shadow an input variable.
- Expressions nested more than 1000 levels deep are rejected.

## Optimizer

Passes repeat until nothing changes:

- **Constant folding and propagation**: `let k = 2 * 3; x + k` becomes `x + 6`.
- **Algebraic simplification**: `x * 1`, `x + 0`, `!!p`, `p && true`.
- **Dead-subexpression elimination**: untaken branches, operands that short-circuiting never
  reaches, and unused lets.

Optimization never changes a result or hides a runtime error. `(x / y) * 0` is kept because `y` may
be zero, and `f + 0.0` is kept because it changes `-0.0`. The unit tests check this by comparing
optimized and unoptimized results on 20,000 random programs.

## Profiling

Instruction counts come from one instrumented run. Time is the mean of `--runs` further runs
(default 1000) without instrumentation, because a single run is too short to time reliably.

## Layout

| Path | Contents |
| --- | --- |
| `src/lexer`, `parser`, `ast`, `checker` | Front end |
| `src/optimizer`, `bytecode`, `vm` | Back end |
| `src/arith.hpp` | Integer semantics shared by the optimizer and the VM |
| `src/pipeline`, `json`, `main` | Orchestration, JSON report, CLI |
| `web/` | Server and single-page UI |
| `tests/` | C++ unit tests; Python CLI and server tests |

## License

[MIT](LICENSE)
