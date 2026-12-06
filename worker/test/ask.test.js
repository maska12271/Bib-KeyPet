// node --test: the Worker's logic against a pretend Claude and an in-memory counter; no key, no network.
import assert from 'node:assert/strict';
import { test } from 'node:test';
import { clean, giveBack, handle, keyTag, MODEL, passwords, take, whoseKey } from '../src/ask.js';

const env = { ANTHROPIC_API_KEY: 'test', PIP_PASSWORDS: 'one:aaaaaaaaaaaaaaaaaaaa,two:bbbbbbbbbbbbbbbbbbbb', USER_LIMIT: '3', TOTAL_LIMIT: '4' };
const ONE = 'aaaaaaaaaaaaaaaaaaaa', TWO = 'bbbbbbbbbbbbbbbbbbbb';

function world(answer = 'Привет!') {
  const w = { asked: [], state: undefined, day: '2026-12-01' };
  w.deps = {
    today: () => w.day,
    counter: {
      take: async (...a) => {
        const r = take(w.state, ...a);
        w.state = r.state;
        return r;
      },
      giveBack: async (user, day) => (w.state = giveBack(w.state, user, day)),
    },
    create: async (params) => {
      w.asked.push(params);
      if (answer instanceof Error) throw answer;
      return typeof answer === 'string' ? { stop_reason: 'end_turn', content: [{ type: 'thinking', thinking: '' }, { type: 'text', text: answer }] } : answer;
    },
  };
  w.ask = async (password = ONE, body = { text: 'привет' }, e = env) => {
    const r = await handle(
      new Request('https://x/ask', { method: 'POST', headers: password ? { authorization: `Bearer ${password}` } : {}, body: JSON.stringify(body) }),
      e,
      w.deps,
    );
    return { status: r.status, ...(await r.json()) };
  };
  return w;
}

test('a question with the password gets an answer from Haiku', async () => {
  const w = world();
  assert.deepEqual(await w.ask(), { status: 200, answer: 'Привет!', left: 2 });
  assert.equal(w.asked[0].model, MODEL);
  assert.deepEqual(w.asked[0].messages, [{ role: 'user', content: 'привет' }]);
});

test('no password, a wrong one or a short one: nothing reaches Claude', async () => {
  const w = world();
  assert.equal((await w.ask(null)).status, 401);
  assert.equal((await w.ask('aaaaaaaaaaaaaaaaaaab')).status, 401);
  assert.equal((await w.ask('short', { text: 'x' }, { ...env, PIP_PASSWORDS: 'one:short' })).error, 'setup');
  assert.equal(w.asked.length, 0);
  assert.deepEqual(passwords('one:short, :aaaaaaaaaaaaaaaaaaaa'), []);
});

test('the limit of one person, then of everyone, then a new day', async () => {
  const w = world();
  for (let i = 0; i < 3; i++) assert.equal((await w.ask(ONE)).status, 200);
  assert.equal((await w.ask(ONE)).error, 'user_limit');
  assert.equal((await w.ask(TWO)).status, 200);
  assert.equal((await w.ask(TWO)).error, 'total_limit');
  assert.equal(w.asked.length, 4);
  w.day = '2026-12-02';
  assert.equal((await w.ask(ONE)).status, 200);
});

test('a failed call does not count', async () => {
  const quiet = console.error;
  console.error = () => {};
  const w = world(Object.assign(new Error('overloaded'), { status: 529 }));
  assert.deepEqual(await w.ask(), { status: 502, error: 'ai_busy' });
  assert.equal(w.state.total, 0);
  console.error = quiet;
});

test('a refusal is answered in words', async () => {
  const w = world({ stop_reason: 'refusal', content: [] });
  assert.match((await w.ask()).answer, /не буду/);
});

const looking = [
  { type: 'text', text: 'Сейчас посмотрю.' },
  { type: 'server_tool_use', id: 's1', name: 'web_search', input: { query: 'погода Таллин' } },
  { type: 'web_search_tool_result', tool_use_id: 's1', content: [{ type: 'web_search_result', url: 'https://www.ilmateenistus.ee/ilm', title: 'Ilm' }] },
];
const cited = [
  { type: 'text', text: 'Завтра в Таллине ' },
  { type: 'text', text: 'минус два', citations: [{ type: 'web_search_result_location', url: 'https://www.err.ee/ilm' }] },
  { type: 'text', text: ', надень шапку.' },
];

test('one search is allowed; an answer from it is whole and names its source', async () => {
  const w = world({ stop_reason: 'end_turn', content: [...looking, ...cited] });
  assert.equal((await w.ask()).answer, 'Завтра в Таллине минус два, надень шапку. ¦ err.ee');
  assert.deepEqual(w.asked[0].tools, [{ type: 'web_search_20250305', name: 'web_search', max_uses: 1 }]);
});

test('no citation: the first page found is the source; a failed search names none', async () => {
  const w = world({ stop_reason: 'end_turn', content: [...looking, { type: 'text', text: 'Минус два.' }] });
  assert.equal((await w.ask()).answer, 'Минус два. ¦ ilmateenistus.ee');
  const failed = { type: 'web_search_tool_result', tool_use_id: 's1', content: { type: 'web_search_tool_result_error', error_code: 'unavailable' } };
  const w2 = world({ stop_reason: 'end_turn', content: [looking[1], failed, { type: 'text', text: 'Не нашёл.' }] });
  assert.equal((await w2.ask()).answer, 'Не нашёл.');
});

test('a search that pauses is gone on with, once', async () => {
  const w = world();
  w.deps.create = async (params) => {
    w.asked.push(params);
    return w.asked.length === 1 ? { stop_reason: 'pause_turn', content: looking } : { stop_reason: 'end_turn', content: cited };
  };
  assert.equal((await w.ask()).answer, 'Завтра в Таллине минус два, надень шапку. ¦ err.ee');
  assert.deepEqual(w.asked[1].messages.at(-1), { role: 'assistant', content: looking });
});

test('the last three exchanges and the time go along, no more', async () => {
  const w = world();
  const history = [1, 2, 3, 4].map((n) => ({ q: `q${n}`, a: `a${n} ¦ err.ee` }));
  await w.ask(ONE, { text: 'а почему?', history, time: 'вторник, 15:20' });
  assert.equal(w.asked[0].messages.length, 7);
  assert.equal(w.asked[0].messages[0].content, 'q2');
  assert.equal(w.asked[0].messages[1].content, 'a2'); // the source stays out of what Claude said
  assert.match(w.asked[0].system, /вторник, 15:20/);
});

test('the answer comes in the app’s language; an app that says none gets Russian', async () => {
  const w = world();
  for (const lang of [undefined, 'en', 'et', 'toString']) await w.ask(ONE, { text: 'x', lang }, { ...env, USER_LIMIT: '9', TOTAL_LIMIT: '9' });
  assert.deepEqual(w.asked.map((a) => /Отвечай (\S+)/.exec(a.system)[1]), ['по-русски', 'по-английски', 'по-эстонски', 'по-русски']);
  assert.equal(clean('Šokolaad ja žanr: „jah“'), 'Šokolaad ja žanr: „jah“');
});

test('bad requests', async () => {
  const w = world();
  assert.equal((await w.ask(ONE, { text: '   ' })).status, 400);
  assert.equal((await handle(new Request('https://x/', { method: 'GET' }), env, w.deps)).status, 404);
  assert.equal(w.asked.length, 0);
});

test('the answer is made drawable: no emoji, no markdown, one line, not too long', () => {
  assert.equal(clean('**Да!** 🎉 Это *просто*:\n- раз\n- два 😊.'), 'Да! Это просто: раз два.');
  assert.equal(clean('«Ёж» — 5 € №1… ок'), '«Ёж» — 5 € №1… ок');
  assert.equal(clean('2 * 2 = 4'), '2 * 2 = 4');
  const long = clean('Это предложение. '.repeat(40));
  assert.ok(long.length <= 400 && long.endsWith('.'), long);
});

/* tools/askkey.py makes the same tags: this one is its test vector too (python tools/askkey.py key 7c0c5f480b44 with this master) */
const MASTER = 'm'.repeat(40);
const ID = '7c0c5f480b44';

test('a keychain key: made from the master and the keychain id, the same in Python', async () => {
  assert.equal(await keyTag(MASTER, ID), 'b1dcd17e4ada8e7e04049f47fa216fde'); // Python's hmac.new(master, b"pip-ask:" + id, sha256)
  assert.notEqual(await keyTag(MASTER, ID), await keyTag(MASTER, '7c0c5f49b588'));
});

test('a keychain with its own key asks without any password', async () => {
  const w = world();
  const e = { ANTHROPIC_API_KEY: 'test', PIP_MASTER: MASTER, USER_LIMIT: '2', TOTAL_LIMIT: '9' }; // no passwords at all
  const key = `k1.${ID}.${await keyTag(MASTER, ID)}`;
  assert.equal((await w.ask(key, { text: 'привет' }, e)).status, 200);
  assert.equal(await whoseKey(e, key), `bib-${ID}`);
  assert.equal((await w.ask(key, { text: 'привет' }, e)).status, 200);
  assert.equal((await w.ask(key, { text: 'привет' }, e)).error, 'user_limit'); // its own count, per keychain
  const other = `k1.7c0c5f49b588.${await keyTag(MASTER, '7c0c5f49b588')}`;
  assert.equal((await w.ask(other, { text: 'привет' }, e)).status, 200);
});

test('a wrong, borrowed or revoked key reaches nobody', async () => {
  const w = world();
  const e = { ANTHROPIC_API_KEY: 'test', PIP_MASTER: MASTER };
  const tag = await keyTag(MASTER, ID);
  assert.equal((await w.ask(`k1.${ID}.${'0'.repeat(32)}`, { text: 'x' }, e)).status, 401); // a made-up tag
  assert.equal((await w.ask(`k1.7c0c5f49b588.${tag}`, { text: 'x' }, e)).status, 401);      // another keychain's tag
  assert.equal((await w.ask(`k1.${ID}.${tag}`, { text: 'x' }, { ...e, PIP_MASTER: 'n'.repeat(40) })).status, 401); // another master
  assert.equal((await w.ask(`k1.${ID}.${tag}`, { text: 'x' }, { ...e, PIP_REVOKED: `7c0c5f49b588, ${ID}` })).status, 401);
  assert.equal((await w.ask(`k1.${ID}.${tag}`, { text: 'x' }, { ...e, PIP_MASTER: 'short' })).status, 401); // a weak master is none
  assert.equal(w.asked.length, 0);
});

test('passwords still work next to the keys', async () => {
  const w = world();
  const e = { ...env, PIP_MASTER: MASTER };
  assert.equal((await w.ask(ONE, { text: 'привет' }, e)).status, 200);
});
