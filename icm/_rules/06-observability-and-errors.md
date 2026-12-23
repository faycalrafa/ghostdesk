# Observability and error handling

Canonical source for structured logging, error propagation, and graceful degradation.

## 1. Principles

- No swallowed errors: an error check is never empty, and a caught error is either handled,
  translated, or rethrown with context.
- Logs carry actionable context (request/call ID, identity, module, duration, operation) but never
  passwords, tokens, OTPs, secrets, or raw personal data beyond what the operation requires.
- A failure never leaves a blank screen, a silent success, or a half-written record. The UI shows a
  localized error with a recovery action (retry, clear filter, return home).
- Do not expose stack traces, SQL/query text, internal hostnames, or provider errors to end users.

## 2. Backend / service

- Use the project's structured logger (see `icm/_rules/11-stack-adapters.md`).
- Check every error; wrap with operation and context.
- Map internal errors to deterministic public codes. Log the internal cause; return only the safe
  message.
- Log lifecycle, startup, health, and background-worker outcomes; fail fast on fatal configuration.

## 3. Frontend / client

- Use the project's structured logger; never `console.log` secrets.
- Wrap async calls in error handling with a fallback state; surface a localized message.
- Add an error boundary at the app root and keep per-page error/empty states.
- Keep API error metadata (status, endpoint, code) for debugging without exposing secrets.

## 4. In-app crash and error Telegram bot

- Add the Telegram bot ([`icm/tools/TELEGRAM_BOT.md`](../tools/TELEGRAM_BOT.md)) to the application
  so the app notifies the user whenever an unhandled crash or critical runtime error occurs
  (instead of sending development-time progress updates).
- Load `bot_token` and `chat_id` from runtime/build config or `icm/tools/tg_config.json`
  (git-ignored); never commit live credentials or hardcode tokens in tracked source.
- Send alerts asynchronously with a short timeout; for fatal crashes where the process is exiting,
  persist the payload locally and flush it on the next app startup.
- Deduplicate and rate-limit repeated errors, strip secrets and raw personal data, and fail
  silently (keeping local logs) when offline or unconfigured.

## 5. Verification

Add tests for error and empty states alongside happy paths. Confirm the logging and crash-alert
paths sanitize secrets and degrade safely when offline or unconfigured. A swallowed error in a
money, auth, or data-integrity path is a release blocker.
