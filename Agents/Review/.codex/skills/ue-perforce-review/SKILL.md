---
name: ue-perforce-review
description: Review Perforce changelists and workspace changes in YanGame; select exact revisions, preview Reconcile, and keep unrelated files out of scope.
type: workflow
tags: [unreal, perforce, review]
requires: []
---

# Perforce review

This skill owns change discovery, workspace reconciliation, revision selection and diff provenance. Gameplay correctness belongs to `ue-gameplay-review`.

## Select the change

- For an unspecified CL, list nonempty pending CLs for the active client, including default. Select the only one; ask when several exist. Do not silently choose a recent submitted CL.
- A named pending CL uses that client's workspace content. A submitted CL uses the submitted revision. A requested shelf uses its shelf snapshot. If the pending CL belongs to another client and its workspace is unavailable, explain the limit and ask before switching to its shelf.
- Record client, CL, file actions and exact revisions at the start. Do not use Git or assume the current local file represents a historical snapshot.

## Reconcile on an Agent review request

1. Obtain connection settings from project `.p4config` and UE SourceControlSettings; call the absolute `C:\Program Files\Perforce\p4.exe`. A CLI failure does not prove P4V or UE is disconnected.
2. Run `p4 reconcile -n` across the project workspace and retain its proposed add/edit/delete list. Never use `-w`; it can overwrite or delete workspace files. Check representative candidates with `p4 ignores -v -i <path>` because ignore text alone does not establish behavior.
3. Identify the requesting development Agent's file set from its handoff, CL and file ownership evidence. If ownership is unclear, ask; do not treat every preview item as part of the task. For confirmed new files only, run a targeted write Reconcile using explicit paths and target CL, then read back `p4 opened -c <CL>`.
4. Inspect the target CL for accidental temporary or backup additions, including names ending in `~`. For a confirmed `add` that has no intended project use, preview `p4 revert -n <exact path>`, then revert that exact addition and check that the local file remains. Never revert edits, deletes or other Agents' files by pattern. Record the cleanup locally; do not send a routine cleanup request to the development Agent. Ambiguous or submitted files remain untouched.

## Read exact content

| Snapshot | Change set | Content |
|---|---|---|
| Current pending/default | `p4 -ztag opened -c <CL>` and `p4 diff -du <explicit target files>` | Workspace target; baseline is the opened depot revision from `p4 print -q` |
| Shelf | `p4 describe -s -S <CL>` and `p4 describe -S -du -a <CL>` | `p4 print -q <depot>@=<CL>`; use the shelf's baseline |
| Submitted | `p4 describe -s <CL>` and `p4 describe -du -a <CL>` | Exact submitted revision and its predecessor |

Read full added files and deleted baselines. Pair move/add with move/delete; check integrations and unresolved files. Binary `.uasset` and `.umap` require matching asset-version inspection; the current editor cannot establish historical shelf content. At the end, recheck the file set and current pending file digests or shelf revisions so the report names its actual snapshot.

Report findings with file and symbol, trigger, impact, evidence, suggested verification and actual validation status. List uninspected assets and commands that did not run. Reconcile preview is not a test pass or a write operation.
