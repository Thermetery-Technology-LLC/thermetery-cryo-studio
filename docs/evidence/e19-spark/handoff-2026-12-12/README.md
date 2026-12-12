# Working files of the E19 worker on the DGX Spark, 2026-12-12

The handoff itself is `docs/design/e19-spark-handoff-2026-12-12.md`. The files here are copied
unchanged from the Spark's scratch folder so that the work can go on from another machine. They
are working files of the session that led the work, not reviewed project documents: the rulings
in them are the lead's, not the owner's, and the paths in them are the Spark's.

- `runwin-lead-rulings.md`, `runwin-plan.md`: the run window (pull request #176): the lead's
  rulings 1 to 53 and the design plan.
- `runwin-round1-close-results.json`, `runwin-round2-results.json`: the agents' reports of the
  round-1 closing pass and of round 2.
- `runwin-pr176-body.md`, `nocap-pr175-body.md`: the sources of the two pull request bodies.
- `nocap-lead-rulings.md`: the no-cap change (pull request #175).
- `alpha-a1-plan.md`, `alpha-a1-lead-rulings.md`, `alpha-a1-open-choices.md`: alpha (W6).
- `gates/gates-g1.log`: the lead's gates on round 1 (`b118f4b1`).
- `measurements/g1-m1.log`: click-to-stop times of round 1 at 20 and 40 million cells.
- `scripts/`: the gate scripts (`lead-gates-rw.sh` for round 1, `lead-gates-rw2.sh` for round 2,
  both source `common.sh`), the measurement scripts (`g1.sh`, `g2.sh`) and the real-window
  capture tool (`shot3.py`).
- `designs/`: the designs the gates and the measurements open.
- `workflows/`: the workflow scripts of the run window and of alpha part 1.
