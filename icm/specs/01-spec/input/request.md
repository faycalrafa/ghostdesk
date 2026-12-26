# Request — GhostDesk 2.2.0: casting and Android TV

Owner, 2026-12-26, verbatim:

> continue and untill every plan is impliemented leave testing tilll the very end after v2.2 is done and implimented don't
> stop even if blockers are in your way you auto decide and continue report to me at the end, push to main although not
> tested

Source plan: [`icm/docs/cast-and-tv-plan.md`](../../../docs/cast-and-tv-plan.md) (tasks T1 to T5). 2.1.0 is finished
(commit `a35f07f`) and archived; its tests were deferred to the end of this run.

Carried over from 2.1.0: `cast` and `av` stay fast-only over Bluetooth; Android has no `cast` service yet, so the
slice adding it marks it `requiresFast`; a phone can host the direct network only if the user granted the permission
through "Find devices without Wi-Fi".
