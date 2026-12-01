# «Спросить»: the Worker

A small Cloudflare Worker between the Pip app and Claude (Haiku 5.5). It holds the API key, so the key is never in the
code or the app, and lets in only whoever has a password.

- `POST /ask` with `Authorization: Bearer <password>` and `{"text": "...", "history": [{"q", "a"}], "time": "..."}`
  answers `{"answer": "..."}` or `{"error": "..."}` (`password`, `user_limit`, `total_limit`, `ai_busy`, `ai`, `setup`).
- Limits per day (midnight UTC): `USER_LIMIT` (20) per password, `TOTAL_LIMIT` (50) in all, in `wrangler.jsonc`. A question
  that got no answer does not count.
- The character and the length of the answers: `SYSTEM` in `src/ask.js`.
- Nothing said is stored or logged; the last few exchanges live in the app's memory for ten minutes.

## Setting it up (once)

All in this folder, in PowerShell.

1. Claude Console (platform.claude.com): buy API credits with auto-reload **off** (then nothing beyond them can be
   spent), and create an API key.
2. A free Cloudflare account (dash.cloudflare.com).
3. `npm install`
4. `npx wrangler login`
5. `npx wrangler deploy` (the first time it asks for a `workers.dev` name; it prints the Worker's address)
6. `npx wrangler secret put ANTHROPIC_API_KEY` and paste the key when asked.
7. A password for each person, at least 16 characters. To make one:
   `$b = New-Object byte[] 18; [Security.Cryptography.RandomNumberGenerator]::Create().GetBytes($b); [Convert]::ToBase64String($b).Replace('+','-').Replace('/','_')`
8. `npx wrangler secret put PIP_PASSWORDS` and paste `name:password`, or `name:password,other:password`. Setting it again
   replaces the whole list.
9. Put the address into `WORKER` in `app/android/app/src/main/kotlin/com/maska12271/pip/PipAsk.kt`, build the app, and
   type the password into its «Спросить» card.

## Looking after it

- `npm test` checks the logic against a pretend Claude (no key, no network).
- `npx wrangler tail` shows requests and errors as they happen.
- A password got out: set `PIP_PASSWORDS` again without it. The key got out: delete it in the Console, make a new one,
  step 6.
