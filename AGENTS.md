# Working on Faceclaw G2 firmware

## Start here

1. Check the current branch, worktree status, and recent commits. Preserve existing work.
2. Read [the current handoff](HANDOFF.md#next-checkpoint) and [roadmap](HANDOFF.md#forward-roadmap). Pick the next open acceptance check within the user's request. The handoff is the current state after a fresh checkout or a context reset.
3. Read the relevant [runbook entry](RUNBOOK.md) for the last passing command and its receipt. Check [known issues](BUGS.md) and use the [input matrix](firmware/standalone/README.md#input-parity-baseline) for claims about supported inputs.
4. Confirm which tools and devices are available. Reproduce the closest passing check before changing its path. If a physical check depends on the owner, continue with independent build or fixture work and record the specific dependency.

## Set up the work you need

- **Firmware and emulator:** Follow [the pinned toolchain and first boot smoke test](TOOLCHAIN.md). Use Blackwall with Renode for standalone acceptance. g2emu is useful for stock UI experiments. Use explicit paths on a new host and a fresh output directory for each run.
- **Android fixtures:** Follow [the Android lab setup](TOOLCHAIN.md#android-input-lab) and the relevant runbook recipe. Use a disposable checkout of the private phone repo and its pinned revision. Target the emulator explicitly. Run Android and Renode regressions one at a time and check available memory before launch. The original Linux bench uses a 5 GiB available-memory buffer.
- **Physical glasses and Q25:** Follow [the physical bench guide](firmware/standalone/hardware/README.md) for fresh Mac or Linux setup, image and dependency pins, and case and Android device selection. Use regular Faceclaw’s built-in Lab Mode for current trials and its patched-stock behavior as the compatibility reference. Older runners may require the archived side-by-side build. The guide records which parts were verified on Linux.
- **Recovery:** Use the exact board, case, bootloader, and recovery-tool pins from the bench guide and runbook. Verify device sides and the recovery route before a hardware run. Existing standalone hardware tests are RAM-only. Get explicit authorization before a persistent flash. Stop the hardware step on a pin, identity, checksum, or recovery preflight mismatch. Leave the phone's regular app and saved pairing intact during lab tests.

## Record and commit checkpoints

- Set the acceptance condition before testing. Label the scope as host, emulator, physical RAM, or persistent hardware. A simulated Band gesture, a reported frame, and a wearer-confirmed image are distinct results.
- After a check passes, add the repeat command, source revision or dependency pins, test scope, observed result, and remaining caveats to [RUNBOOK.md](RUNBOOK.md). Add or link a small receipt in [evidence/](evidence/) with exact measurements or hashes as appropriate. Link the most recent verified checkpoint and the next actionable step from [HANDOFF.md](HANDOFF.md#next-checkpoint).
- Once an implementation passes, record any concrete improvement worth revisiting under **Follow-up after parity** in its runbook entry. Link the passing baseline, name the component and expected benefit, and give one measurable comparison that would justify the change. Mark unmeasured benefits as hypotheses. Use the [post-parity index](HANDOFF.md#post-parity-follow-ups) for cross-cutting work. Leave optional improvements deferred until the functional stack reaches parity or the owner explicitly reprioritizes one.
- Put failures, inconclusive runs, and blockers in the handoff or [BUGS.md](BUGS.md). Include enough detail for a later agent to reproduce the issue. Leave the acceptance gate open.
- When a milestone changes status, update the handoff roadmap and the count in [README.md](README.md) together. Update the input matrix when its coverage changes. Only count milestones that meet their written acceptance conditions.
- Commit each verified checkpoint with its source, replay instructions, and shareable evidence. Keep unrelated edits out of the commit. Verify the diff and working tree, and push to the authorized branch when requested. Report the commit, what passed, and any remaining owner action.
- Keep credentials, device identifiers, raw USB and phone logs, vendor images, extracted stock code or blobs, APKs, dumps, and backups local. Record source pins, hashes, and acquisition or build instructions for inputs another operator must obtain.
