# Module map and bench console

The console gives Riley one place to see what is running, what changed, what still needs work, and which bench actions are available. The runbook and receipts remain the source of detailed procedures and evidence. Link to them from the relevant module or revision so the overview stays readable.

## Module details

Click a module heading or its callout on the exploded glasses to open that module's history and work list. Keep the variant dropdown available for comparing builds. Show four short lists in the detail view.

| List | What belongs there |
| --- | --- |
| **Done** | Fixes and features that landed, with the module revision, a short summary, and the highest scope verified for that revision. |
| **Needs work** | Missing behavior, known problems, and checks still required for the current milestone. Include the next test or blocker when known. |
| **Planned improvements** | Agreed changes that can be scheduled after the required work. |
| **Possible improvements** | Ideas and deferred experiments. State what the idea would improve and how to measure it if we pick it up. |

Show where a result came from, such as host, emulator, physical RAM, or installed hardware. Keep a fix's implementation and its verification separate. A change can be implemented with its physical check still open. One item can link to multiple receipts as coverage expands.

## Versions and sync

- Reconcile the Mac and PC work in the shared Git repository before extracting or rearranging firmware code.
- Keep a Git-tracked catalog with stable module names, independent module revisions, and links to source commits and evidence. The console should derive its summary from that catalog. The catalog does not require splitting the firmware into Git submodules.
- Give each build an overall version and a manifest that pins every included module revision. Keep the last qualified revision visible alongside newer experiments. Present an update relative to the selected target profile, such as Daily or Lab.
- When both benches change the same module, reconcile their changes and verify the combined behavior before recording a new module revision. Preserve receipts and local test results with their original scope. Keep raw audio and private captures local.

## Read-only bench view

Connect to the case using the existing bench tooling. Show case connection, each temple, boot origin, and build identification where the hardware provides enough information. Use an explicit unknown state when an older build lacks a manifest or readback cannot establish its identity.

For each readable build, show its overall version, module revisions, and which revisions have an applicable update. Show application storage used and available, including reserved regions. Distinguish build-time RAM totals and stack reserve from observed memory or stack low and high watermarks. Display measured ranges with their workload and units. Link or show scoped logs for the selected side and run.

## Bench actions and updates

- Wrap the existing repeatable scripts for RAM loading, readback, collecting counters or logs, and returning to installed boot. Show the target side, build, progress, and outcome for each action.
- Add write controls after the read-only view and RAM actions are dependable. Check target identity, compatibility, recovery support, and usable space including reserved regions and staging before offering a write. Insufficient space blocks the write.
- Start incremental updates by building a new application image from the selected module revisions and deploying that verified image. Evaluate smaller transfers or in-place module replacement separately once the firmware and recovery path support them.

## Current framework

Open [the module map](module-map.html) and select a module heading or callout to see its source history, evidence, work lists, and which variants belong together. Use Build comparison to see each profile's revision pins. An unspecified cell means the saved recipe or receipt does not establish that module's selection.

[The catalog](module-catalog.js) tracks the eight functional modules across earlier and current Daily, the offline and Mac runs at `9d8c636`, and Okay Nabu RAM 039. The two `9d8c636` presets distinguish the compiled host recipe from the physical Mac recipe with seeded bonds and ALS telemetry. A shared revision can appear under different configurations or evidence scopes.

Catalog IDs identify a behavior revision independently of a firmware image hash. Add a new ID when behavior changes. Record a source commit, verification scope, and receipt, then pin the relevant build profile. Preserve earlier revisions. Keep alternate implementations and configuration choices visible, including brightness curves, spoken-wake runtimes, and experimental rendering paths. Some later receipts verify a subset of a module's behavior.

The presets are curated snapshots. Generated manifests and read-only case inspection are separate follow-ups. Before marking a unified firmware candidate qualified, rebuild with its exact dependencies and options, compare the image size and recovery boundaries, then run the same workload against the last qualified build.

On Linux, run `python3 docs/install-module-console-launcher.py` once from this checkout to add **OpenFCLW Module Console** to the app drawer. The launcher opens this checkout in the default browser.

The [Daily offline rebuild audit](../evidence/m23-daily-offline-rebuild-dec04.json) records the exact options, revision pins, image hashes, capacity and verification scope. Dropdown selections let you compare variants. The offline Daily build is the fixed, hash-verified preset.
