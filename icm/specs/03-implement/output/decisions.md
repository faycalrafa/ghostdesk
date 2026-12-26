# Decisions taken during the run

- Plan and spec approved by auto-proceed.
- One release (v2.0.0) is part of "ship it to main".
- Local commit after each passing slice; push only after the full check.
- 2026-12-26: the owner chose Option B and to stop after planning. The approvals above cover slices 1 to 38 only; slices 39 to 55 and the release need a new one.
- 2026-12-26: owner approved slices 39 to 55 and said: "don't stop until you are done with 2.0 and it's built, tested and pushed, decide the rest yourself". This covers commits and the push to main (GhostDesk and icm-template). The v2.0.0 tag and release were not asked for and stay gated.
- 2026-12-26, slice 44: added linux/CMakeLists.txt to its file list (test_ota and test_update_check must link gd_service.c).
