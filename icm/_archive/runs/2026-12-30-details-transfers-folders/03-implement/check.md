pass

All 20 slices were checked again after the second pass (see the end of `changes.md`). The first version of this file said `pass` for slices whose code was connected to nothing and for test stories that were empty; its lines are replaced by these.

| Slices | Checked by |
|---|---|
| 1 | versions, `links.py`, `site.test.mjs` |
| 2, 3 | `test_can`, `CanTest` |
| 4 to 7 | `BlockedTest`, `desktop/test/connection.test.tsx`, `desktop-shots`, `MainScreensTest` |
| 8, 9, 14 | `test_chat_media`, `ChatMediaTest`, `fetch-e2e` (all twelve stories; `old` against 3.5.0) |
| 10, 11 | `test_nearby_{resume,parts}`, `NearbyPartsTest`, `fetch-e2e` `send`, `nearby-e2e --android` (cut and going on) |
| 12, 13 | `test_transfer_log`, `TransferLogTest`, `desktop/test/transfers.test.tsx` |
| 15 to 17 | `test_share`, `LocalFilesTest`, `FolderTest`, `desktop-shots` |
| 18, 19 | `OwnControlTest`, `RemoteTargetTest`, `desktop/test/live.test.tsx`. **Not measured on the Pixel 5** (owner) |
| 20 | `words.test.ts`, `check_ui.py`, `check_caps.py`, `links.py` |
