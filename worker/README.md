# «Спросить»: the Worker

A small Cloudflare Worker between the Bib app and Claude (Haiku 5.5). It holds the API key, so the key is never in the
code or the app, and lets in only a keychain with its own key (or, for a few people, a password).

- `POST /ask` with `Authorization: Bearer <key or password>` and `{"text": "...", "history": [{"q", "a"}], "time": "..."}`
  answers `{"answer": "..."}` or `{"error": "..."}` (`password`, `user_limit`, `total_limit`, `ai_busy`, `ai`, `setup`).
- Limits per day (midnight UTC): `USER_LIMIT` (20) per keychain or password, `TOTAL_LIMIT` (50) in all, in `wrangler.jsonc`. A question
  that got no answer does not count.
- The character and the length of the answers: `SYSTEM` in `src/ask.js`.
- Claude may search the web once a question (`SEARCH` in `src/ask.js`; $0.01 a search, on top of the tokens); the answer
  then ends ` ¦ <site>`, which Bib shows as a small line under it. Web search can be switched off for the whole account in the Claude Console.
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
7. Every keychain carries its own key, so nobody types anything. Make the master secret once:
   `python tools/askkey.py new` (from the repository's folder), keep a copy in `backup/ask-master.txt` (not in the
   repository: lose it and every key made from it is lost), and `npx wrangler secret put PIP_MASTER` with the same text.
8. Put the address into `WORKER` in `app/android/app/src/main/kotlin/com/maska12271/bib/BibAsk.kt` and build the app.
9. Each keychain, once, with the cable in (firmware 1.13.0 or newer): `python tools/askkey.py write COM10`. It reads the
   board's address, makes `k1.<address>.<tag>`, writes it into the board (it survives updates, also over Bluetooth)
   and checks it came back. The app asks Bib for the key when they connect. A keychain flashed from the web panel
   has none until this is done.

   For a few people there are still passwords, at least 16 characters: `npx wrangler secret put PIP_PASSWORDS` with
   `name:password,other:password` (the app takes a password typed in an older version when the keychain has no key).

## Looking after it

- `npm test` checks the logic against a pretend Claude (no key, no network).
- `npx wrangler tail` shows requests and errors as they happen.
- A keychain's key got out, or it was stolen: `npx wrangler secret put PIP_REVOKED` with its address (12 hex digits),
  `id,id` for several; it is turned off at once and the others go on. The master got out: a new one (step 7), and every
  keychain written again. A password got out: set `PIP_PASSWORDS` again without it. The Claude key got out: delete it in the Console, make a new one,
  step 6.
