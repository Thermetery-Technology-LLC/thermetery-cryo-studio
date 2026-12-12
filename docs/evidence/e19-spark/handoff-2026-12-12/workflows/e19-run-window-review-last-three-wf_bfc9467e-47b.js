export const meta = {
  name: 'e19-run-window-review-last-three',
  description: 'Read-only review of the three unreviewed run-window commits (22ccc3c6, 952d9433, d64ddacb) and of one untraced observation from Windows. One agent, no edits, no push.',
  phases: [
    { title: 'Review', detail: 'one Opus reviewer, read-only', model: 'opus' },
  ],
}

const REVIEW = {
  type: 'object',
  properties: {
    verdict: { type: 'string', enum: ['sound', 'sound after fixes', 'not sound'] },
    findings: { type: 'array', items: { type: 'object', properties: {
      severity: { type: 'string', enum: ['blocking', 'should-fix', 'minor'] },
      commit: { type: 'string' },
      where: { type: 'string', description: 'file:line' },
      problem: { type: 'string' },
      failure_scenario: { type: 'string', description: 'concrete inputs or sequence, and what the user or a test then sees' },
      how_checked: { type: 'string', description: 'what you ran or read; say "by reading" if not run' },
      proposed_fix: { type: 'string' },
    }, required: ['severity', 'commit', 'where', 'problem', 'failure_scenario', 'how_checked', 'proposed_fix'] } },
    checked_and_sound: { type: 'array', items: { type: 'string' } },
    windows_observation: { type: 'string', description: 'the engine line after a cancelled GPU transient run: expected or not, why, and where the text is built (file:line)' },
    not_checked: { type: 'array', items: { type: 'string' } },
  },
  required: ['verdict', 'findings', 'checked_and_sound', 'windows_observation', 'not_checked'],
}

phase('Review')
const r = await agent(`You are a reviewer. Your task is to find what is wrong in three commits, not to confirm them. Be economical: this review has a small budget, so read the three diffs and what they touch, run a few targeted checks, and report. Aim for at most about 70 tool calls; put what you could not reach into not_checked.

CONTEXT. Cryo Studio is a native C++20 / Vulkan / Dear ImGui desktop app with a voxel conduction solver for cold plates (sources under native/). The branch agent/e19/run-window adds a modal run window with a measured progress bar and a Cancel button that stops the work. The worker thread (apps/cryostudio/solver_thread.cpp) publishes a progress snapshot (a stage note, and the measured state of the solve in progress); an ImGui-free model (apps/cryostudio/ui/run_window_model.{hpp,cpp}, class RunWindowTracker) decides what the window and the status bar show; a headless probe (--plate-cancel-probe, apps/cryostudio/plate_e2e_cli.cpp) reads the same snapshot. The folder is /home/jiachengliu/cryo-wt/e19 at commit d64ddacb5e160bdc4219e9236108e6a18917cbb1 (already pushed; the lead's gates pass on it: whole battery 321 of 321, GPU label 34 of 34, identity dumps unchanged; Windows passes too).

THE THREE COMMITS (git show each; they are the last three of the branch):
- 22ccc3c6, lead ruling 49: when a note that differs from the current one is published under the same token and the solve shown is not a single solve, the solve is dropped from the snapshot; the job's next measured report puts the new one in. A single solve keeps its bar through post-processing; a note re-published with the same text keeps the solve; nothing is decided by the fraction's value. (SolverThread::applyProgressNote, publishProgress, a test-only progress observer.)
- 952d9433, lead ruling 50: the coupled and the loop lane do not publish the engine's "done" note (cryo::plate::kDoneProgressNote, used at the emit sites in libs/plate/src/simulate.cpp and libs/coupled/src/coupled.cpp with the same characters); the plate-auto lane and the probe's plate mode keep it.
- d64ddacb, lead ruling 53: when a run that outranks a cancelled march becomes live while that march still runs (reachable only through the startup flag --plate-demo), the window follows the new run and "Run cancelled." comes once, on the frame on which no march runs any more. Only RunWindowTracker::frame changes.
The rulings' full text is the last section of /home/jiachengliu/e19-scratch/runwin/lead-rulings.md ("Rulings after round 2's review and fix pass", rulings 48 to 53); read only that section.

LOOK FOR, most important first:
(a) 22ccc3c6: a state in which the window now shows less than is true or something untrue. Which lock orders a note publish against a solve report from the solver's monitor callback, and can a report that was produced before the note re-insert the finished solve after it was dropped? Does any lane publish a note DURING a solve (the engine's own notes, the transient lane's step notes, a sweep's point notes), so that a running solve's bar disappears? Does a single solve ever lose its bar? Is the transient bar ("step k of N", not from the solve) untouched? Does the probe (fraction trigger, its "went on after the cancel" check, its solve lines) still behave for the plate, loop, coupled and transient modes?
(b) 952d9433: is any emitted byte changed (a note that reaches a dump, a log line a test pins, the probe's plate-mode note lines)? Can the lanes' filter hide a note that is not the engine's done note? Can a coupled or loop window show an empty or stale stage because "done" was the only note? Is a literal "done" left at an emit site that the filter would miss?
(c) d64ddacb: is the new branch in RunWindowTracker::frame right for the frames around the hand-over (the march stops on the same frame the plate run starts; the plate run ends before the march stops; the user cancels the plate run too; two notices)? Could it change what a user sees in the ordinary cases (one run at a time)? Is the commit's claim true that no user path can start a run while a cancelled job is stopping: check the gates in apps/cryostudio/window_app.cpp for the top bar's Run, the menu, keys, a sweep advancing to its next point, and the recovery prompt.
(d) The tests the commits add (apps/cryostudio/tests/solver_thread_test.cpp, tests/run_window_model_test.cpp): does each fail for the defect it is named for; is any timing-dependent?
(e) GCC 16.1 with -Wall -Wextra -Werror: anything in the changed lines that newer GCC would flag (the Windows build passed, so only say so if you see a real risk on another configuration).

ONE MORE QUESTION (answer in windows_observation, by reading only, a few minutes at most): the Windows session saw that in a GPU transient probe run the engine line printed after the cancel ends "nmin=30000 (degenerate c=0 -> cheb k=3 a=30)] [chunk=twotier f=10 p=50]", while the engine line at the start has no "(degenerate ...)" part. Find where that text is built (the GPU backend's label under native/libs/conduction/src/vk/) and say whether a label that changes after a cancelled or very short solve is expected, or points at state a cancel leaves behind that the next solve would inherit.

RULES. READ-ONLY in /home/jiachengliu/cryo-wt/e19: do not edit, build or run ctest there, and run no git command that writes. You may run the already-built probe binary copy /home/jiachengliu/e19-scratch/runwin/g1/cryostudio-probe (it is the build of d64ddacb) on small designs only (nothing above 5 million cells, one run at a time; export CRYO_VALIDATION_DIR=/home/jiachengliu/cryo-wt/e19/validation), and you may compile small standalone programs under /home/jiachengliu/e19-scratch/runwin/review5/ that link the real ui/run_window_model.cpp and run_progress.cpp (an earlier reviewer's driver is under /home/jiachengliu/e19-scratch/runwin/review3/ui/model/). Never kill processes by pattern. No push, nothing under docs/.

Return findings with a concrete failure scenario each. A suspicion you could not make concrete goes to not_checked, not to findings.`, { label: 'review:last-three', phase: 'Review', schema: REVIEW, model: 'opus', effort: 'high' })
return { stage: r ? 'complete' : 'review failed', review: r }