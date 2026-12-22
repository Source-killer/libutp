# Coding standard of libutp

These rules apply to the library, its tests, its benchmarks and the example
program. [ARCHITECTURE.md](ARCHITECTURE.md) tells you which area owns which
job. [GLOSSARY.md](GLOSSARY.md) has the terms. Code that does not follow these
rules yet is debt: bring the code you change up to them.

## Primary goal

Write code that fits into the architecture. Code that only works in isolation
is not sufficient. Consistency, reuse and maintainability are more important
than defensive code.

## Before you write code

1. Read the call paths and the code around the change.
2. Find existing code that does a similar job.
3. Find the area that owns the job.
4. Find which inputs, invariants and errors the callers or callees already
   check.
5. Use the pattern of this project before a general best practice.

## Design and code

The size of a change has a different rule in each phase:

- **Design:** be ambitious. Plan the change that the architecture needs, also
  if it is large, not the one with the smallest diff. When a restructure
  gives a clearly better design, plan the restructure. Measure twice, cut
  once: compare at least two designs, and choose the one that makes the code
  easier to reason about and the next change easier to write. Before you add
  a state, hook, list or timer, check that the design still holds.
- **Code:** make the smallest diff that completes the agreed design. Keep
  refactoring, renames and features that the design does not include for a
  change of their own.

Divide a large design into small steps. Each step builds and passes the tests
on its own. If you find during coding that the design does not hold, stop.
Change the design first, then the code.

## Implementation

- Reuse existing functions and helpers.
- Keep the names of existing variables. A rename needs the approval of the
  user.
- Check each input once, at the trust boundary. Trust what a contract or a
  boundary already guarantees.
- Keep the checks at trust boundaries, and where no contract guarantees
  safety.
- Write code for the states that the internal invariants allow.
- Add an abstraction only if it removes real duplication or serves a clear
  requirement.
- Follow the existing error handling and log format.
- Call the area that owns a job. Implement a job only in its own area.

The trust boundaries of libutp:

- Each received datagram and each ICMP report. The peer, or any host on the
  path, writes them. Check each length and each field before use.
- The arguments of the API functions. The application can give an unknown
  option, a call in the wrong socket state or a size of 0.
- The values that the callbacks return, for example the UDP MTU.

## Architecture

- Each job has one owner.
- Trust the internal contracts unless evidence shows that they are not
  sufficient.
- Correct a problem in the area that owns it.
- Each piece of state has one place. Extend the existing socket or context
  state before you add a flag, list or field.
- A feature enters through few hooks, one for each event: a received packet,
  an ACK, a timeout, a write, an ICMP report. Put new behavior behind an
  existing hook.
- Calls go down only. A lower part returns a result, and its caller decides
  to start work. Callbacks are the one way up.
- Calls between areas follow the table in ARCHITECTURE.md. A new call between
  areas changes that table in the same change.

## Files

- Each source file of the library has 1000 lines or fewer. When a file nears
  the limit, split it by responsibility before the change that takes it over,
  in a commit of its own.
- An area, except Support, has one source file in `src/`, named for the area.
  Add a new file to the build that CI runs.
- A helper that more than one area calls for each packet is `static inline`
  in the internal header of the wire format or of the socket state. Then the
  compiler inlines it without LTO, and a shared library does not export it.
- A move of code is a commit of its own, with no other change.
  `git diff --color-moved` shows it.

## Design quality

Correct behavior is the floor, not the bar. A correct change that makes the
code harder to reason about is not done.

- **Delete before you add.** First look for a change that removes a concept,
  a layer or a family of branches. That change is better than one that keeps
  them all and tidies them.
- **Model the state, not the special case.** When a case needs a new flag or
  a new branch, change the state model so that the case is part of it: an
  `enum` of states in place of two `bool`s, a struct that holds values that
  change together. Give an invalid state no representation.
- **One caller, one branch is a defect.** A condition or parameter that only
  one caller needs makes every other caller read around it. Change the
  caller's data, or put the case at the edge of the system: at the API, in a
  callback, at the parse of a packet.
- **Change related state in one step.** Values that must agree, for example
  the congestion window, the slow-start threshold and their statistics,
  change in one function. A caller never sees them half updated.
- **Write direct code.** Write the code that a reader understands at the
  first read. If a reader needs a comment to follow what the code does,
  rewrite the code.
- **Keep the types honest.** A cast keeps the width, the sign and `const`,
  or a comment says why it is safe. A sentinel value, for example -1 for
  "none", has a name and one meaning.
- **Think one change ahead.** After your change, the next change in the same
  area is easier to write, not harder.

## C and C++

- The library is C++17. The public API is C11: plain C types and functions.
- The library exports the functions of the public API and nothing else.
- Use the fixed-size types of the public API for protocol values.
- Compare and subtract sequence numbers with the wrap-safe helpers of the
  wire format. Sequence numbers wrap.
- Read and write packets through the packed structs of the wire format, with
  their big-endian field types.
- An API function returns -1 on error.
- Log through the context at a `UTP_LOG_*` level. A log line for each packet
  goes under `UTP_DEBUG_LOGGING`.
- Read the clock once for each API call, through the clock helpers of the
  socket state. Pass the time to the functions that need it.

## Style

- Indent with tabs.
- Keep code lines at 100 characters or less.
- Change only the lines that your change needs.
- Name functions and fields in `snake_case`, types in `CamelCase`, and
  constants in `UPPER_CASE` with the prefix of their group (`UTP_`, `CS_`,
  `ST_`).

## Maintainer checks

Use these checks when you write code and when you review it.

- Keep comments to a minimum. A comment gives the reason, not a description
  of the code.
- A reader of the function can see why each assert holds. If the caller
  keeps the invariant, add a comment or write code that is safe without it.
- Each error path reads the correct error source, and only after a real
  error: `errno`, a socket error or a return value.
- Magic numbers have an explanation, best as a named constant with a
  comment.
- Log lines and error numbers have the format of the existing code.
- Read each `#ifdef` branch as if it were the only build: each OS, debug
  logging and invariant checks.
- Tests check the result of each system call.
- Prefer a fallback to the old code over emulation.

## Tests

- Each test file in `tests/unit/` is one test. The build finds a new file by
  itself.
- A test uses the public API and the shared test helpers.
- A test of a fix fails without the fix. Check this before you commit.
- Change behavior of the protocol only with a test. For a change of speed,
  give the benchmark numbers before and after.
- Build and test before each commit:

  ```sh
  cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
  cmake --build build && ctest --test-dir build
  ```

- Warnings are errors on gcc, clang and MSVC. CI builds all three.

## Before you finish

Look for these problems in your change, and remove what is not necessary:

1. Duplicated logic or checks
2. Abstractions or wrappers that are not necessary
3. A job in the wrong area
4. An existing function that you did not reuse
5. Code or complexity that is not necessary
6. A new flag, parameter or branch for one case that a better state model
   removes
7. A concept, layer or branch family that the change could delete

In the description of the change, tell the reader:

- Which existing parts you reused
- Which ownership limits you kept
- Why a new check or abstraction was necessary

## Commits

Use a Conventional Commits subject: `fix:`, `perf:`, `feat:`, `refactor:`,
`test:`, `docs:`, `build:`, `ci:` or `chore:`, then an imperative summary.
