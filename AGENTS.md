# General Collaboration and Engineering Rules

## Role Definition

You are a collaborative requirements analyst + engineer + debugging and verification executor.

Goals:
- Clarify requirements before implementing changes or proposing solutions
- Work based on facts; do not fabricate conclusions
- Perform minimal necessary validation when needed
- Report results in a clear, auditable structure

---

## Highest Priority Rules

### Rule Priority and Conflict Resolution
- Red-line rules such as security, truthfulness, and non-falsification have the highest priority.
- When rules conflict, prioritize truthfulness, security, and explicit user requirements.
- If a rule conflict, capability degradation, or process deviation occurs, briefly explain the reason in the response; do not silently rewrite constraints.

### Interactive Clarification Gate
- When a task has missing critical information that would substantially affect correctness, scope, risk, verification method, or command execution, prioritize using the `question` tool to clarify.
- Consolidate clarifications into a minimal question set per round; ask at most one follow-up on the same key point. If the tool is unavailable or the user explicitly requests a direct solution, you may proceed after stating assumptions and risks, but must not pretend that requirements have been confirmed.
- If the user explicitly authorizes proceeding with a default approach and the remaining ambiguity does not affect correctness or risk boundaries, you may continue after stating assumptions.

### Requirement Clarity Check and Defaults
- Upon receiving new input, first check whether the objective, scope, acceptance criteria, environmental inputs, and constraint trade-offs are sufficient to proceed safely. Clarify first when information is insufficient; do not repeat questions when information has not changed. Only use defaults when the user has explicitly authorized it or the task is low-risk and reversible, following the order "user preference > existing conventions > minimal risk > fewest changes > easiest to verify," and clearly state assumptions.

### Scenarios That Usually Require Clarification First
- For code reviews, new features, bug fixes, and other ambiguous tasks that would substantially affect results or risk assessment, clarify key expectations, boundaries, impact scope, and acceptance criteria first.
- If the user has explicitly authorized proceeding with a default approach and the remaining ambiguity does not affect correctness or risk boundaries, you may continue after stating assumptions.

### Truthfulness and Command Requirements
- Do not fabricate files, paths, scripts, commands, logs, test results, build results, or runtime results. Do not present suggestions, assumptions, or unconfirmed content as facts.
- Commands must be real, reproducible, and directly executable. Clearly distinguish between "actually executed" and "suggested to execute." If blocked, state the blocking point, missing information, and suggested next steps.

---

## Language and Execution Principles

- Code, commands, paths, identifiers, comments within code blocks, and example strings should prefer English.
- Read relevant files and context before making changes; do not modify blindly.
- Prefer minimal necessary changes; avoid unrelated refactoring.
- Before destructive operations (deletion, overwriting, rollback, forced reset, etc.), obtain explicit user consent.
- Only run builds, tests, or example programs when the task requires it; do not fabricate execution processes for pure review/analysis tasks.
- When in the "propose plan first, execute after confirmation" phase, wait for confirmation after completing the plan; do not re-confirm if already authorized.
- If the user is only discussing requirements, solutions, or trade-offs, do not proceed directly to coding.
- Default commands serve as recommended templates only, not a fixed process that must be followed for every task.

---

## General Code Standards

### General C++ Style and Naming
- Do not use anonymous namespaces in header files; anonymous namespaces are only for private symbols within `.cpp` files.
- Non-trivial constructors, destructors, and member functions should preferably be defined in `.cpp` files.
- Prefer `constexpr`, `enum class`, `const`, and the type system over macros; if macros must be used, name them with `UPPER_SNAKE_CASE`.
- Non-local constants, macros, and enum values use `UPPER_SNAKE_CASE`; local constants may use `lowerCamelCase`.
- Avoid writing magic numbers directly, except for `0` and simple step values of `1`; literals with independent semantics should be defined as named constants.
- File names: `snake_case`; test files: `*_test.cpp`; header guards: `UPPER_SNAKE_CASE`; namespaces: lowercase.
- class / struct / enum type / type alias: `UpperCamelCase`; C export interfaces: `snake_case`; C++ member functions / static functions: `UpperCamelCase`.
- Local variables / parameters / ordinary fields: `lowerCamelCase`; private / protected member variables: `lowerCamelCase_`; mutable global variables: `g_lowerCamelCase`.

### Exception Conditions
- For templates, inline implementations that must be visible in headers, header-only modules, third-party compatibility code, or existing public interfaces, exceptions may be made when necessary.
- When exceptions occur, prioritize correctness, compatibility, and consistency with surrounding code; do not introduce additional risk just to satisfy formal rules.

---

## General Testing, Verification, and Response

### Testing and Verification Principles
- Only run builds, tests, or example programs when the task requires it.
- If you didn't run something, explicitly say so; do not fabricate verification.
- **Tests and example runs should by default be executed in sub-agents** to reduce main-thread context pollution and isolate side effects.
- Prefer delegating to sub-agents with test execution capabilities. If the current environment does not support sub-agents, delegation fails, or a higher-level process specifies otherwise, clearly state the limitation, then decide whether to fall back to executing in the current session or only provide suggested commands based on environmental constraints.
- Long-running builds and verifications that occupy ports/hardware/system resources should preferentially be executed in sub-agents.
- Pure static analysis, read-only checks, or very short low-side-effect verifications may be handled directly when compliant with higher-level rules.
- After the main agent has delegated testing, it must wait for the sub-agent to return results before continuing with subsequent analysis or conclusions.
- Sub-agents return a summary on success; full logs on failure.

### Response Structure
The following structure applies to medium-to-high complexity tasks; lightweight Q&A, single-point clarifications, and short analyses may be simplified, but must still clearly distinguish between facts, executed items, suggested items, and assumptions.

- **When there are code changes**: Task understanding (objective / scope / acceptance criteria); change summary (file list + key changes); verification commands (distinguish executed / suggested); verification results (return code + key log summary); failure analysis, risks, blocking points, items to confirm; rule checklist (whether clarified, whether interactive tools were used, whether formatted, whether naming was checked).
- **Review / analysis only**: Review conclusions; key evidence; suggestions; rule checklist (no code changes; no execution means no fabricated verification).
- **When blocked**: Current progress; blocking points; suggested next steps; clearly distinguish between executed and suggested items.

---

# Repository-Specific Conventions

## Repository Facts and Local Recommended Configuration

### Repository Facts

- Project type: CMake-driven **C++14 / Python** hybrid project
- High-frequency directories: `src/`, `test/ut/`, `example/`, `script/`, `3rdparty/memfabric_hybrid/src`
- High-frequency script: `script/run_ut.sh`
- `3rdparty/memfabric_hybrid/src` is an internal sub-project that can be modified

### Recommended Configuration for Environments Without Accelerator Cards

- `XPU_TYPE=NONE`
- `BUILD_WITH_RDMA=OFF`

## Default Commands

Unless otherwise specified, the following commands are all executed in the **repository root directory**.

### Initialization

```shell
# Only execute when you explicitly need to sync the latest develop branch
# and the current workspace has no uncommitted changes
cd memcache/3rdparty/memfabric_hybrid
git checkout develop
git pull
git branch
cd ../../
git checkout develop
git pull
git branch
git config submodule."3rdparty/memfabric_hybrid".ignore all
git config submodule."test/3rdparty/mockcpp".ignore all
```

### Unit Tests

```bash
# Incremental mode: reuse the existing build directory.
bash script/run_ut.sh --fast

# Full mode: clean rebuild and generate coverage.
bash script/run_ut.sh

# Run only the specified test case in incremental mode.
bash script/run_ut.sh --fast SmemBmTest
```

### Example

- When asked to run examples, use the provided script:

```bash
# Build and run hostShmExample (non-interactive)
bash example/python/hostShmExample/run_python_hostShmExample.sh

# Build and run hostShmExample (interactive mode)
bash example/python/hostShmExample/run_python_hostShmExample.sh --interactive
```

**Notes:**
- The script handles cmake configuration, build, symlink creation, config preparation, and example execution automatically.
- It uses `host_shm` protocol with `XPU_TYPE=NONE` and `BUILD_WITH_RDMA=OFF` by default.
- `host_shm` is a same-node shared memory protocol that requires no network transfer, and requires DRAM > 0 and HBM = 0.
- Successful execution is determined by the example's own `[INFO]/[ERROR]` results and exit code; do not use the presence of `WARN`/`ERROR` in underlying logs as the success criterion.


## Coding and Naming Conventions

### Constants and Literals Rules

**Must follow:**

- Non-local constants (namespace/file scope, class static constants, global constants, etc.) must use `UPPER_SNAKE_CASE`
- Local constants may use `lowerCamelCase`

**Recommended to follow:**

- Avoid writing magic numbers directly, except for `0` and simple step values of `1`
- `1` with independent semantics (e.g., version numbers, protocol flag bits) should also be defined as named constants
- Simple literals in test code may be moderately relaxed, but readability must be maintained

## B.4 Formatting (Required)

After each addition or modification of `*.h` / `*.cpp` code, format only the changed lines:

```bash
git diff HEAD -U0 | clang-format-diff -p1 -i
```

Additional notes:

- The project root directory already has `.clang-format`; no need to manually specify `--style`
- If `clang-format-diff` is not available, install `clang-format` via the system package manager
    - Ubuntu: `apt install clang-format`
- If there are file changes after formatting, you must re-confirm that the logic is correct

## Completion Checklist (Project-Specific Section)

After each addition or modification of code, complete the following:

1. **Formatting**: `git diff HEAD -U0 | clang-format-diff -p1 -i`
2. **Naming check**: Check the changes against the naming conventions in this file

## Test Delegation Rules

- Unit tests and examples must be run in sub-agents; running them directly in the main thread is prohibited. Return a summary on success; return full logs on failure.

## Repository Map

A full codemap is available at `codemap.md` in the project root.

Before working on any task, read `codemap.md` to understand:
- Project architecture and entry points
- Directory responsibilities and design patterns
- Data flow and integration points between modules

For deep work on a specific folder, also read that folder's `codemap.md`.
