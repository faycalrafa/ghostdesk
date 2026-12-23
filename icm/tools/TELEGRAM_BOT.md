# Telegram crash and error alert bot

This Telegram bot is **not** for agent development progress updates or pipeline checkpoints.
Instead, **add this bot to the application itself** so the app notifies the user whenever an
unhandled crash or critical runtime error occurs.

## Setup

1. Create a bot with `@BotFather` and copy its bot token.
2. Send the bot one message, then read your `chat_id` from `getUpdates` (or use `@userinfobot`).
3. For local development or build-time injection, copy `icm/tools/tg_config.example.json` to
   `icm/tools/tg_config.json`, fill both values, and restrict permissions:

```bash
cp icm/tools/tg_config.example.json icm/tools/tg_config.json
chmod 600 icm/tools/tg_config.json
```

```json
{
  "bot_token": "123456789:REPLACE_WITH_YOUR_BOT_TOKEN",
  "chat_id": "000000000"
}
```

Alternatively, supply `TG_BOT_TOKEN` and `TG_CHAT_ID` via environment variables, build secrets,
or runtime app configuration. `icm/tools/tg_config.json` is git-ignored and must never be committed.

## Telegram Bot API contract

Send alerts directly from the app (or its backend relay) to the Telegram Bot API:

```text
POST https://api.telegram.org/bot<TOKEN>/sendMessage
Content-Type: application/json
```

Request body:

```json
{
  "chat_id": "<chat_id>",
  "text": "<b>Crash: {AppName} {version}</b>\n...",
  "parse_mode": "HTML"
}
```

- Escape `<`, `>`, and `&` in all dynamic values (exception messages, stack traces, module names).
- Keep the final `text` strictly under **4096 characters** (truncate the stack trace excerpt first).
- Use a short connect/read timeout (e.g. 5–10 seconds) and ignore non-2xx responses after logging
  locally.

## In-app integration requirements

1. **Hook crash and error paths:** wire the bot into the application's global
   uncaught-exception / fatal-crash handler, error boundary, and critical error logger.
2. **Never block the UI or cause a secondary crash:** run network calls off the main thread inside
   safe error handling. For fatal crashes where the process is terminating, persist the formatted
   crash payload to local disk first and flush it on the next app startup.
3. **Deduplicate and rate-limit:** fingerprint repeated errors (e.g. exception class + top stack
   frame) and enforce a cooldown window so crash loops do not spam the user or hit Telegram `429`
   rate limits.
4. **Include actionable context:**
   - app/project name and version (`versionName` / build)
   - OS, device/runtime, and environment (debug vs release)
   - module, screen, or operation where the failure occurred
   - exception type, safe message, and trimmed stack trace excerpt
   - ISO-8601 UTC timestamp
5. **Degrade gracefully:** when offline, missing credentials, or disabled by the user, skip
   sending silently and keep the error in local logs.

## Security and privacy

- Keep `icm/tools/tg_config.json` untracked and `chmod 600`; never hardcode live bot tokens in
  tracked source files or public repositories.
- Never include passwords, auth tokens, OTPs, API keys, raw PII, exact location coordinates, or
  sensitive payloads in alert messages.
- Do not log the bot token or full request URL when a send fails.
- Rotate the token with `@BotFather` immediately if it is ever exposed or committed.
- If the app sends crash reports to an external service, disclose that behavior in the app's
  privacy policy.
