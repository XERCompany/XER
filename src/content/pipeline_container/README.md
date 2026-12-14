# PipelineContainer — the XER-branded local CI/CD subsystem

`src/content/pipeline_container` — a subsystem of the XER project for
local building, testing, packaging and deployment of applications inside
isolated Docker containers. It operates on a project folder on the user's
machine; Git, remote repositories, accounts and cloud services are
**not required**. First platform: **Windows**; the design is portable.

---

## 1. Concept and positioning

**PipelineContainer** is a local CI/CD application with a graphical
interface (LSUI — the Lua-scripted UI over Win32 shipped with XER).
The user picks a project folder, configures a sequence of CI/CD steps
(or picks up a ready `pipeline.xerpipe.yaml` from the folder) and runs
it manually. Every step executes inside an isolated Docker container
through the **Docker Engine API on localhost** — no external services.

**Who it is for:**
- developers who need CI without GitHub/GitLab/cloud;
- teams in a closed perimeter (code never leaves the machine);
- XER users who want reproducible one-click artifacts;
- teaching/demo scenarios where transparency matters.

**Problems it solves:**
- reproducible builds in clean containers;
- tests without "works on my machine";
- artifact packaging and local deployment;
- journals, run history, cancel and retry.

## 2. User flow

1. The user opens **XER Pilot** (GUI) → welcome screen.
2. Picks a local project folder (folder picker).
   If it contains `pipeline.xerpipe.yaml`, it loads automatically;
   otherwise a template with wizard editing is offered.
3. Pipeline screen: stage/step list, images, mounts, timeouts.
   A **Run** button.
4. Run screen: live log (streaming stdout/stderr), current step,
   progress, **Cancel** / **Retry** buttons.
   Dangerous stages (`confirm: true`) and dangerous commands ask for
   a modal confirmation showing the exact command.
5. Result screen: status, timing, artifacts ("open folder" button),
   zip archives, errors with log excerpts.
6. History screen: past runs (`history.jsonl`), one-click re-run,
   cleanup of old runs.

## 3. Functional requirements

| Requirement | Implementation |
|---|---|
| Container build | stages with `image:` execute in Docker |
| Tests | same steps, status from exit code |
| Arbitrary commands | `run:` inside `sh -c` in the container |
| Artifact packaging | glob rules → copies into the run folder, zip via `Content::Archive` |
| Local deployment | `deploy.target_dir` — copy artifacts out |
| Journals | per-step `.log` in `.xerpipe/runs/<run_id>/`, secrets redacted |
| Notifications | `RunEvent` events → UI (MVP: status icons; toasts later) |
| History | `history.jsonl` + run folders, prune by keep-last |

## 4. Architecture

```
┌────────────────────────────────────────────────────────┐
│ XER Pilot (LSUI/Lua, Win32)  — screens, events         │
└──────────────┬─────────────────────────────────────────┘
               │ RunEvent/Confirm callbacks
┌──────────────▼─────────────────────────────────────────┐
│ XER Conveyor (pipeline_runner) — run orchestrator:     │
│ stages in order, steps, timeouts, cancel, artifacts    │
└──┬─────────────┬──────────────┬──────────────┬─────────┘
   │             │              │              │
┌──▼───────┐ ┌───▼───────┐ ┌────▼──────┐ ┌─────▼───────┐
│XER Harbor│ │XER Vault  │ │XER Ledger │ │ XER Depot   │
│docker_   │ │pipeline_  │ │run_history│ │ artifact_   │
│engine    │ │security   │ │           │ │ store       │
└──┬───────┘ └───────────┘ └───────────┘ └─────┬───────┘
   │ Docker Engine API                          │ zip
   │ (HTTP localhost)                           │
┌──▼──────────────┐                  ┌──────────▼────────┐
│ XER::Network    │                  │ XER::Content::    │
│ ::Fetch/Post    │                  │ Archive           │
│ (net_client)    │                  │                   │
└─────────────────┘                  └───────────────────┘
```

Key decisions:
- **Docker is the only container backend**, and only through the
  engine HTTP API (`http://localhost:2375` or `DOCKER_HOST`). The
  docker CLI is never invoked: create/start/inspect/logs/remove all
  go through REST.
- The HTTP transport is the **project network API**
  `XER::Network::Fetch/Post` (`src/network/net_client`) — no direct
  libcurl, no external libraries.
- YAML is the real **yaml-cpp** library (xer_sync_dev manifest).
- Local steps (`local: true` / fallback) run through
  `content::process::Process` (XER API) with streaming capture.
- Results storage — `<project>/.xerpipe/`: `runs/<run_id>/` with logs
  and artifacts, `cache/` for cache volumes, `history.jsonl`.

## 5. Pipeline format — `pipeline.xerpipe.yaml`

```yaml
name: my-project-ci
version: 1
run_timeout: 3600          # overall run ceiling, seconds

project:
  root: .                  # relative to the pipeline file
  readonly: true           # sources are never modified (see §6)

engine:
  prefer: docker           # docker | auto (local — fully containerless)
  fallback_local: true     # when Docker is unreachable, run steps locally
                           # without isolation, with an explicit warning

variables:                 # injected into the env of every step
  CONFIGURATION: Release

stages:
  - name: build
    image: myregistry/builder:latest   # image; empty — stage is local
    workdir: /src
    timeout: 1200
    mounts:
      - type: project       # project root
        target: /src
        readonly: true
      - type: artifacts     # per-run results volume
        target: /out
        readonly: false
      - type: cache         # reusable cache across runs
        target: /cache
        readonly: false
    env:
      VERBOSE: "1"
    steps:
      - name: compile
        run: cmake --build out --config "$CONFIGURATION"
        timeout: 900        # 0 → stage timeout → run timeout
        workdir: /src       # optional
        env:
          JOBS: "8"
        continue_on_error: false

  - name: test
    image: myregistry/builder:latest
    steps:
      - name: unit
        run: ctest --test-dir out --output-on-failure

  - name: deploy
    confirm: true           # dangerous stage — modal confirmation
    steps:
      - name: pack
        run: echo staged

artifacts:
  - name: binaries
    path: out/bin/**        # glob: * — one component, ** — any depth
    archive: true           # additionally zip into the run folder

deploy:
  target_dir: ./local-deploy   # local artifact deployment
```

## 6. File handling

- **Project selection** — folder picker; `project.root` is normalized
  to an absolute path relative to the pipeline file.
- **Passing files to containers** — only through explicit bind mounts:
  the project defaults to **read-only** (`/src`), the artifacts volume
  is writable (`/out`), the cache is reusable.
- **Sources are never modified** under `readonly: true`: `:ro` is
  enforced at the engine level, and artifact copying is one-way —
  out of the container/project into `.xerpipe/runs/<run_id>/artifacts/`.
- **Artifact storage** — glob rules; path structure is preserved;
  `archive: true` produces `<name>.zip` via `XER::Content::Archive`.
- **Cleanup**: containers are `--rm`-semantic (removed on completion
  through the API `DELETE ?force=true`); old runs are pruned
  (keep-last 50).

## 7. Security

- **Container isolation**: network is off by default
  (`NetworkMode: none`); enabling it is an explicit run flag.
- **File access restriction**: only declared mounts are passed;
  the project is read-only; `custom` writable mounts and `deploy`
  outside the project require confirmation.
- **Safe command handling**: steps execute inside the container with
  `sh -c` and no host-shell pass-through; the docker API receives argv
  as an array, not a host-shell string.
- **Confirmation of dangerous operations** (`XER Vault`): `confirm: true`
  stages plus a heuristic for dangerous local commands (`rm -rf /`,
  `iex`, writes into system32, ...) — a modal dialog with the full
  command text.
- **Secret protection**: values registered in Vault are masked (`***`)
  in all logs and events before hitting disk; pipeline files should
  reference environment variables through `env` instead of embedding
  secrets.
- **Path jail checks**: artifacts/deploy never escape the allowed roots
  (`PathWithin` with `..` canonicalization).
- **The tcp-engine trust boundary**: `localhost:2375` without TLS is a
  local interface reachable by processes on the machine; the subsystem
  never exposes it externally and never accepts remote base_urls
  without explicit user configuration. npipe is unsupported by the XER
  transport — probe reports this honestly.

## 8. Interface (XER Pilot)

LSUI screens (Lua + `ui.*` canvas API, Win32 frames):

1. **Welcome** — project folder picker, recent projects.
2. **Pipeline** — stage/step tree, yaml editor (mono field),
   validity indicator, Docker status (probe: engine version or
   instructions to enable tcp).
3. **Run** — live autoscrolled log, current step, elapsed/remaining,
   cancel button; confirmation modals.
4. **Result** — status bar, step table (name/status/time/code),
   artifacts with open-folder links, error excerpts.
5. **History** — run table (id, status, duration, pipeline),
   actions: open log, re-run, delete.

Visual direction: the dark engineering XER theme, a branded
"conveyor" orange accent for the active step, monospaced log,
minimal decoration; no third-party logos or brand elements.

## 9. Reliability

- **Cancel**: the cancel flag is checked in poll loops; the container
  is killed through the API (`DELETE force`), local processes via
  `Kill()`.
- **Timeouts**: step → stage → run in descending priority; a breach
  yields the `timeout` status and the container/process is destroyed.
- **Errors**: API transport failures do not instantly sink a run —
  the poll loop retries; a step failure stops the stage unless
  `continue_on_error` is set.
- **Re-run**: one command from history — the same spec.
- **Cleanup**: containers are always removed (including cancel/timeout);
  temporary run folders are pruned; orphan containers carry the
  `xer.pipelinecontainer` label for external garbage collection.

## 10. MVP plan

**Required for MVP (v0.1):**
- [x] yaml-cpp loading and validation of `pipeline.xerpipe.yaml`
- [x] DockerEngine: probe/pull/create/start/inspect/logs/remove via
      `XER::Network` over the localhost HTTP API
- [x] Conveyor: stages/steps, timeouts, cancel, live log, secrets
- [x] Ledger: history.jsonl + per-run folders, prune
- [x] Depot: glob artifact collection, zip, deploy target_dir
- [x] Vault: redaction, jail, dangerous commands/stages
- [x] core selftest (`RunPipelineContainerSelftest`)
- [ ] XER Pilot GUI (LSUI): Welcome/Run/Result minimum
- [ ] integration run on a Windows machine with Docker Desktop

**MVP acceptance criteria:** the example pipeline below executes
end-to-end on a Windows host with Docker Desktop: the image pulls,
the log streams into the UI, artifacts are collected and deployed
locally, the history entry reads back, cancel works at any step.

**Later versions (not MVP):** pipeline wizard templates, parallel
stages, image matrices, cache eviction policies, toast notifications,
re-run of failed steps only, macOS/Linux hosts, TLS engines,
Windows-container images.

## 11. Brand style

| Module | Name | Role |
|---|---|---|
| pipeline_runner | **XER Conveyor** | run orchestrator |
| docker_engine | **XER Harbor** | Docker Engine API client |
| run_history | **XER Ledger** | journal and history |
| artifact_store | **XER Depot** | artifacts and deployment |
| pipeline_security | **XER Vault** | secrets and confirmations |
| UI (LSUI) | **XER Pilot** | control cabin |

Tone — engineering, calm; terms — "run", "stage", "step";
no borrowed brands or logos.

## 12. Constraints and assumptions

- Not required: Git, remote repositories, accounts, clouds.
- Required: **Docker Desktop on Windows** with
  `Expose daemon on tcp://localhost:2375 without TLS` enabled (or a
  `DOCKER_HOST` pointing at a tcp engine). When the engine is missing
  or silent, probe explains it honestly; with `fallback_local: true`
  steps execute locally without isolation under an explicit warning,
  with `false` the run fails with instructions before the first step.
- Images inside containers are Linux images (the Docker Desktop
  default); Windows containers are out of MVP scope.
- yaml-cpp is mandatory: without it CMake excludes the subsystem with
  an explicit message (the dependency is in the xer_sync_dev manifest).
- Authenticated registries are out of MVP scope (public or already
  pulled images only).

## Implementation plan and decisions to approve

**Stages:**
1. ✅ Core: types/config/security/history/artifacts/docker_engine/runner + selftest.
2. ⬜ Pilot GUI on LSUI: Lua → C++ API binding, Welcome/Pipeline/Run/Result/History screens.
3. ⬜ Integration check on Windows with a real Docker Desktop.
4. ⬜ Pipeline templates for typical projects (cmake, node, python).

**Decisions requiring approval:**
1. TCP localhost:2375 as the only Docker API transport (npipe is
   unsupported by the XER network stack) — accept, or add an
   npipe transport to `XER::Network` (separate task).
2. `fallback_local` defaulting to `true` (in the pipeline template),
   with the missing-isolation warning always visible in the UI.
3. Pipeline format `version: 1` — freeze the MVP fields; extensions
   strictly additive.
4. File name/location: `pipeline.xerpipe.yaml` at the project root;
   storage in `.xerpipe/` alongside — confirm.
5. LSUI as the Pilot GUI framework (instead of a dedicated
   Win32/Skia application).
6. Default images for wizard templates — candidates:
   `debian:stable-slim` with toolchain installation in a step, or a
   branded `xer/builder` image (publishing is a separate decision).
