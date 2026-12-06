/* «Спросить»: the question from the Bib app -> Claude -> a short answer Bib can draw. Plain JavaScript with the Claude
   call and the counter passed in, so the tests run it without Cloudflare or a key (index.js wires the real ones). */

export const MODEL = 'claude-haiku-5-5';
const MAX_QUESTION = 500; // characters: eight seconds of speech are far under it
const MAX_ANSWER = 400;
const MAX_HISTORY = 3;
const MIN_PASSWORD = 16;

/* the language chosen in the app ("lang"); an app that does not say is an older one, which speaks Russian */
const LANGS = {
  ru: { say: 'по-русски', refusal: 'Про это я говорить не буду. Спроси что-нибудь другое.' },
  en: { say: 'по-английски (in English)', refusal: 'I won’t talk about that. Ask me something else.' },
  et: { say: 'по-эстонски (eesti keeles)', refusal: 'Sellest ma ei räägi. Küsi midagi muud.' },
};

const system = (say) => `Ты — Биб, маленький живой брелок: на круглом экране у тебя два белых глаза и настроение. \
С тобой говорит твой человек. Вопрос пришёл голосом и распознан телефоном, так что в нём возможны ошибки.
Отвечай ${say} и коротко: одно–три предложения, не длиннее 300 знаков. Ты тёплый, любопытный и немного озорной, \
о себе говоришь в мужском роде. Сначала ответь по делу, потом, если к месту, добавь что-нибудь своё.
Только обычный текст: без эмодзи и смайликов, без разметки, списков и звёздочек.
У тебя есть поиск в интернете, один на вопрос. Ищи только то, без чего верно не ответить: погоду, новости, цены, \
расписания, свежие события; на остальное отвечай сразу. О самом поиске не говори, ссылок и названий сайтов не пиши. \
Если нужен город, а его не назвали, спроси какой. Что происходит в телефоне, ты не знаешь — так и скажи, \
не выдумывай. Если не уверен, признайся. Ты для простых вопросов и коротких разговоров: на большую работу честно \
ответь, что она тебе не по силам.`;

/* the basic tool, one search a question ($0.01 each): more would cost more and keep Bib waiting */
const SEARCH = { type: 'web_search_20250305', name: 'web_search', max_uses: 1 };

/* before the site's name at the answer's end: Bib shows what follows it on its own small line (ui/ask.c) */
const FROM = ' ¦ ';

/* what was said after the search (before it there may be "let me look"); a cited answer comes in several blocks */
function said(content) {
  const found = content.map((b) => b.type).lastIndexOf('web_search_tool_result');
  return content.slice(found + 1).filter((b) => b.type === 'text');
}

/* where it was found, as a site's name: Anthropic wants the source shown with what came from a search */
function source(content) {
  const cited = said(content).flatMap((b) => b.citations || []).find((c) => c.url);
  const result = content.find((b) => b.type === 'web_search_tool_result' && Array.isArray(b.content))?.content[0];
  const url = cited?.url || result?.url;
  return url ? new URL(url).hostname.replace(/^www\./, '') : '';
}

/* what Bib's fonts have (tools/fonts.sh); everything else (emoji, arrows, stress marks) would be a gap on the screen */
const NOT_DRAWABLE = /[^\x20-\x7EŠšŽž -ÿ‐-‧‰-›€™↑↓−Ѐ-џҐґ№]/gu;

export function clean(text) {
  let s = text
    .normalize('NFC')
    .replace(/^[ \t]*(#{1,6}|[-*•>])[ \t]+/gm, '') // headings, list marks, quotes
    .replace(/\*\*|__|`/g, '')
    .replace(/\*([^*\n]+)\*/g, '$1')
    .replace(/\s+/g, ' ') // one line: it goes to Bib as lines of text
    .replace(NOT_DRAWABLE, '')
    .replaceAll('¦', '') // the source's mark, see FROM
    .replace(/ {2,}/g, ' ')
    .replace(/ ([.,!?…:;])/g, '$1')
    .trim();
  if (s.length <= MAX_ANSWER) return s;
  s = s.slice(0, MAX_ANSWER);
  const end = Math.max(s.lastIndexOf('. '), s.lastIndexOf('! '), s.lastIndexOf('? '), s.lastIndexOf('… '));
  if (end > MAX_ANSWER / 2) return s.slice(0, end + 1);
  return s.slice(0, s.lastIndexOf(' ') > 0 ? s.lastIndexOf(' ') : s.length) + '…';
}

/* PIP_PASSWORDS: "name:password,name:password", one per person; short passwords are refused */
export function passwords(secret) {
  return (secret || '')
    .split(',')
    .map((p) => {
      const at = p.indexOf(':');
      return at < 0 ? null : { user: p.slice(0, at).trim(), password: p.slice(at + 1).trim() };
    })
    .filter((p) => p && p.user && p.password.length >= MIN_PASSWORD);
}

async function sha256(s) {
  return new Uint8Array(await crypto.subtle.digest('SHA-256', new TextEncoder().encode(s)));
}

/* whose password this is, or null; compares hashes, every one of them, so the time taken says nothing */
export async function whose(secret, given) {
  const g = await sha256(given);
  let user = null;
  for (const p of passwords(secret)) {
    const h = await sha256(p.password);
    let diff = 0;
    for (let i = 0; i < h.length; i++) diff |= h[i] ^ g[i];
    if (!diff) user = p.user;
  }
  return user;
}

/* A keychain's own key, written into it at the factory (tools/askkey.py): "k1.<id>.<tag>", the id the keychain's address
   (12 hex digits), the tag the first 16 bytes of HMAC-SHA256(PIP_MASTER, "pip-ask:<id>") in hex. The Worker needs no list
   of keychains: it makes the tag again. PIP_REVOKED ("id,id") turns single keychains off. */
const KEY = /^k1\.([0-9a-f]{12})\.([0-9a-f]{32})$/;

export async function keyTag(master, id) {
  const k = await crypto.subtle.importKey('raw', new TextEncoder().encode(master), { name: 'HMAC', hash: 'SHA-256' }, false, ['sign']);
  const mac = new Uint8Array(await crypto.subtle.sign('HMAC', k, new TextEncoder().encode(`pip-ask:${id}`)));
  return [...mac.slice(0, 16)].map((b) => b.toString(16).padStart(2, '0')).join('');
}

/* the keychain this key belongs to ("bib-<id>", a user like any other), or null */
export async function whoseKey(env, given) {
  const m = KEY.exec(given);
  if (!m || !env.PIP_MASTER || env.PIP_MASTER.length < 32) return null;
  const [, id, tag] = m;
  if ((env.PIP_REVOKED || '').split(',').map((s) => s.trim()).includes(id)) return null;
  const want = await keyTag(env.PIP_MASTER, id);
  let diff = 0;
  for (let i = 0; i < want.length; i++) diff |= want.charCodeAt(i) ^ tag.charCodeAt(i);
  return diff ? null : `bib-${id}`;
}

async function whoIs(env, given) {
  return (await whoseKey(env, given)) || (await whose(env.PIP_PASSWORDS, given));
}

/* the day's counts; take() before the call (so two at once cannot slip past), giveBack() if it failed */
export function take(state, user, day, userLimit, totalLimit) {
  const s = state && state.day === day ? state : { day, total: 0, users: {} };
  const mine = s.users[user] || 0;
  if (mine >= userLimit) return { state: s, ok: false, why: 'user_limit' };
  if (s.total >= totalLimit) return { state: s, ok: false, why: 'total_limit' };
  return {
    state: { day, total: s.total + 1, users: { ...s.users, [user]: mine + 1 } },
    ok: true,
    left: Math.min(userLimit - mine - 1, totalLimit - s.total - 1),
  };
}

export function giveBack(state, user, day) {
  if (!state || state.day !== day || !state.users[user]) return state;
  return { day, total: state.total - 1, users: { ...state.users, [user]: state.users[user] - 1 } };
}

const str = (v, max) => (typeof v === 'string' ? v.trim().slice(0, max) : '');

function messages(body, question) {
  const out = [];
  const history = Array.isArray(body.history) ? body.history.slice(-MAX_HISTORY) : [];
  for (const h of history) {
    const q = str(h?.q, MAX_QUESTION), a = str(h?.a, MAX_QUESTION).split(FROM)[0];
    if (q && a) out.push({ role: 'user', content: q }, { role: 'assistant', content: a });
  }
  out.push({ role: 'user', content: question });
  return out;
}

const reply = (status, body) => new Response(JSON.stringify(body), { status, headers: { 'content-type': 'application/json; charset=utf-8' } });

/* deps: create(params) = client.messages.create, counter = { take(user, day, userLimit, totalLimit), giveBack(user, day) },
   today() = "2026-12-01" (UTC, so a day starts at midnight UTC) */
export async function handle(request, env, { create, counter, today }) {
  if (new URL(request.url).pathname !== '/ask' || request.method !== 'POST') return reply(404, { error: 'not_found' });
  if (!env.ANTHROPIC_API_KEY || (!passwords(env.PIP_PASSWORDS).length && !env.PIP_MASTER)) return reply(500, { error: 'setup' });
  const auth = request.headers.get('authorization') || '';
  const user = auth.startsWith('Bearer ') ? await whoIs(env, auth.slice(7).trim()) : null;
  if (!user) return reply(401, { error: 'password' });

  let body;
  try {
    const raw = await request.text();
    body = raw.length > 10000 ? null : JSON.parse(raw);
  } catch {
    body = null;
  }
  const question = str(body?.text, MAX_QUESTION);
  if (!question) return reply(400, { error: 'bad_request' });

  const day = today();
  const slot = await counter.take(user, day, Number(env.USER_LIMIT) || 20, Number(env.TOTAL_LIMIT) || 50);
  if (!slot.ok) return reply(429, { error: slot.why });

  const time = str(body.time, 80);
  const lang = Object.hasOwn(LANGS, body.lang) ? LANGS[body.lang] : LANGS.ru;
  const SYSTEM = system(lang.say);
  try {
    const params = {
      model: MODEL,
      max_tokens: 2048, // the thinking and the search count too; the answer itself is kept short by the prompt
      output_config: { effort: 'low' },
      system: time ? `${SYSTEM}\nСейчас у твоего человека: ${time}.` : SYSTEM,
      messages: messages(body, question),
      tools: [SEARCH],
    };
    let r = await create(params);
    let content = r.content;
    if (r.stop_reason === 'pause_turn') { // the search took long: Claude goes on from where it stopped
      r = await create({ ...params, messages: [...params.messages, { role: 'assistant', content }] });
      content = [...content, ...r.content];
    }
    if (r.stop_reason === 'refusal') return reply(200, { answer: lang.refusal, left: slot.left });
    const answer = clean(said(content).map((b) => b.text).join(''));
    if (!answer) throw new Error(`no text, stop_reason ${r.stop_reason}`);
    const from = source(content);
    return reply(200, { answer: from ? `${answer}${FROM}${from}` : answer, left: slot.left });
  } catch (e) {
    await counter.giveBack(user, day); // a question that got no answer does not count
    console.error('Claude:', e?.status || '', e?.message || e); // never the question or the key
    return reply(502, { error: e?.status === 429 || e?.status === 529 ? 'ai_busy' : 'ai' });
  }
}
