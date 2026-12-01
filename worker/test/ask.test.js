// node --test: the Worker's logic against a pretend Claude and an in-memory counter; no key, no network.
import assert from 'node:assert/strict';
import { test } from 'node:test';
import { clean, giveBack, handle, MODEL, passwords, take } from '../src/ask.js';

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

test('the last three exchanges and the time go along, no more', async () => {
  const w = world();
  const history = [1, 2, 3, 4].map((n) => ({ q: `q${n}`, a: `a${n}` }));
  await w.ask(ONE, { text: 'а почему?', history, time: 'вторник, 15:20' });
  assert.equal(w.asked[0].messages.length, 7);
  assert.equal(w.asked[0].messages[0].content, 'q2');
  assert.match(w.asked[0].system, /вторник, 15:20/);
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
