# Request (2026-12-29, verbatim)

add credits to any open source project weve taken from like tailremote, and update the repo meta data, than make a detailed plan for this run and stop ,

Pasted brief:

Integrate `lightsout-relay` (`relay/`) end-to-end into Lightsout (`linux/`, `desktop/`, `shared/reach/`, and `relay/` itself) so that:
1. Lightsout Desktop and CLI discover and rank live relays/nodes automatically using a 3-tier Master Microserver bootstrap chain sorted closest-to-furthest.
2. Sealed offline message caching (up to 5 MiB per user, valid for 48 hours, stored by a **maximum of 3 nodes per job**) works as an optional chore on BOTH `lightsout-relay` micro-servers AND Desktop/CLI computers alongside STUN/TURN.
3. Desktop and CLI include a real capability self-test that strictly gates which chores the user is allowed to turn on based on what their computer can actually do (e.g., STUN/TURN + Cache, Cache-only, or ineligible).
4. When a Desktop computer acts as a relay and/or caching node, it shows a **Mini Traffic Dashboard** of the live traffic/jobs it is handling (usernames/peers, content type, connection type with link/IP, bytes, and status).
5. The Master Microserver periodically challenges registered nodes to verify live reliability and automatically pushes unreliable nodes off the directory.

Follow `AGENTS.md` and the ICM pipeline (`01-spec` → `02-plan` → `03-implement` → `04-verify`), keep every source file <= 500 lines, match the Linear/Obsidian Dark UI kit (`icm/docs/ui-kit.md`, `icm/_rules/13-design-language.md`, `icm/_rules/15-ui-consistency.md`), and keep `site/` and `icm/docs/features.md` in sync.

---

### 1. Three-Tier Master Microserver Discovery & Closest-First Sorting
Implement a deterministic bootstrap & discovery chain across `linux/src/net/`, `desktop/`, and `relay/`:

1. **Tier 1 — Hardcoded Master List (compiled defaults):**
   - Define a small ordered list of hardcoded master microserver endpoints (`wss://...` / `https://...`) in a single canonical source synced between `relay/` and `linux/src/net/`.
   - Always try Tier 1 first so a fresh install works even if GitHub is unreachable.
2. **Tier 2 — GitHub-Hosted Master List (`relay/masters.json`):**
   - Add `relay/masters.json` in this repo (fetched from `https://raw.githubusercontent.com/faycalrafa/ghostdesk/main/relay/masters.json`), strictly schema-validated:
     ```json
     {
       "version": 1,
       "updated_at": "YYYY-MM-DD",
       "masters": [
         { "id": "master-eu-1", "signal_url": "wss://signal-eu.example.com/ws", "api_url": "https://signal-eu.example.com", "region": "eu-west", "lat": 48.8566, "lon": 2.3522 }
       ]
     }
     ```
   - Fetch Tier 2 over HTTPS (4s timeout) whenever no Tier 1 master is reachable OR in the background to refresh the local cache at `~/.config/ghostdesk/relay-masters.json` (merge + deduplicate with hardcoded defaults; reject non-`https`/`wss` or malformed entries; never block startup offline).
3. **Tier 3 — First Online Master Becomes Source of Truth:**
   - Probe candidate masters in order (Tier 1 hardcoded → Tier 2 GitHub/cached).
   - The **first reachable, healthy master** (`GET /healthz` + WS connect) becomes the active **Source of Truth**.
   - Query it (`GET /api/nodes/discover` or WS `discover` / `directory`) to obtain the live list of currently alive:
     - Active master servers (for seamless failover if the current master drops)
     - Active STUN/TURN relay nodes (`capabilities` containing `"stun"`, `"turn"`)
     - Active sealed message caching nodes (`capabilities` containing `"cache_node"`)
   - Refresh the live directory periodically (every 60s and on network change) and fail over automatically if the active master drops.
4. **Closest-to-Furthest Sorting:**
   - **Coarse pre-selection (when > 8 nodes exist):** Ask the master for top candidates pre-ranked by region/Haversine distance hint (when available) + lowest load (`active_allocations`) + reliability score.
   - **Authoritative RTT sort (closest → furthest):** Run bounded parallel UDP STUN Binding probes (and lightweight WS/HTTP ping for cache/signal-only nodes, 1500ms timeout) and sort strictly ascending by **measured median RTT (ms)**, breaking ties by lower load and demoting/dropping unresponsive nodes.
   - Surface the sorted list (endpoint/IP, region, capabilities, measured RTT ms, active source-of-truth master) in `GET /api/hub/state`, `ghostdesk internet status`, and Desktop `Settings › Over the internet`.

(The pasted brief ends here: goals 2 to 5 have no detailed section of their own.)
