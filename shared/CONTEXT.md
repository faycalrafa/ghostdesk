# shared — context

One job: shared pure-C11 codecs and utilities reused by Linux and Windows hosts.

## Public interfaces

- `TailOpus.h` / `TailOpus.c` — in-tree Opus audio encoder/decoder.
- `MiniQr.h` / `MiniQr.c` — compact QR code matrix generator (used by Windows only; Linux no longer builds it).
- `transfer_pacer.h` — file transfer pacing helper.

## Data and state

- Stateless helpers and caller-owned buffers; zero dynamic external library dependencies.

## Invariants and gotchas

- Keep strictly C11-standard and warning-free under `-Wall -Wextra -Werror`.

## Applies

- `icm/_rules/07-file-size-and-boundaries.md` — file cap and boundaries
- `icm/_rules/11-stack-adapters.md` — compiler standards
