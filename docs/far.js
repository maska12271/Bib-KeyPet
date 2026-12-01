/* A far friend: both phones carry the two Pips' 8-byte markers (ui/friend.h) through a public MQTT broker.
   The Android app speaks the same wire (PipFarWire.kt): keep the two alike.
     code    16 letters both people share; from it the topic and the key
     topics  keypet/<24 hex of the code>/<who>/m  my Pip's newest marker, /on  "1" while my phone is here; both retained
     payload 12 bytes of iv, then AES-256-GCM of "<unix seconds> <body>", the topic as the added data
   Lines to Pip: "far on <friend there 0|1>", "far off", "far <marker>". From Pip: "@A far <marker>". */
'use strict';
(() => {
const BROKER = 'wss://broker.hivemq.com:8884/mqtt';
const ALPHA = 'ABCDEFGHJKLMNPQRSTUVWXYZ23456789'; /* 32 letters, none that look alike */
const HOUR = 3600, GAME_OLD = 60; /* s: a marker this old says nothing any more (a game's much sooner) */
const enc = new TextEncoder(), dec = new TextDecoder();
const hex = a => [...a].map(x => x.toString(16).padStart(2, '0')).join('');
const sha = async s => new Uint8Array(await crypto.subtle.digest('SHA-256', enc.encode(s)));
const now = () => Math.floor(Date.now() / 1000);
const join = (...parts) => {
  const out = new Uint8Array(parts.reduce((n, p) => n + p.length, 0));
  parts.reduce((at, p) => (out.set(p, at), at + p.length), 0);
  return out;
};
const str = s => { const b = enc.encode(s); return join([b.length >> 8, b.length & 255], b); };
function packet(head, ...parts) {
  const body = join(...parts), len = [];
  let n = body.length;
  do { const x = n % 128; n = (n - x) / 128; len.push(n ? x | 128 : x); } while (n);
  return join([head], len, body);
}

const clean = text => {
  const c = [...String(text || '').toUpperCase()].filter(ch => ALPHA.includes(ch)).join('');
  return c.length === 16 ? c : '';
};
const newCode = () => [...crypto.getRandomValues(new Uint8Array(16))].map(x => ALPHA[x & 31]).join('');
const shown = code => (code.match(/.{1,4}/g) || []).join('-');

let cur = null; /* the session: one code, reconnecting until stopped */

const there = s => [...s.peers.values()].some(Boolean);
const line = () => cur && cur.up ? 'far on ' + (there(cur) ? 1 : 0) : null;
const state = () => !cur ? 'off' : !cur.up ? 'connecting' : there(cur) ? 'peer' : 'on';

async function seal(s, topic, body) {
  const iv = crypto.getRandomValues(new Uint8Array(12));
  const ct = await crypto.subtle.encrypt({name: 'AES-GCM', iv, additionalData: enc.encode(topic)}, s.key, enc.encode(now() + ' ' + body));
  return join(iv, new Uint8Array(ct));
}
const write = (s, bytes) => { if (s.ws && s.ws.readyState === 1) s.ws.send(bytes); };
/* in the order asked for, though sealing takes a moment; body null: clears what the broker keeps */
function publish(s, kind, body) {
  const topic = s.base + s.who + '/' + kind;
  s.out = s.out.then(async () => write(s, packet(0x31, str(topic), body === null ? [] : await seal(s, topic, body)))).catch(() => {});
}

async function published(s, topic, payload) {
  const [who, kind] = topic.slice(s.base.length).split('/');
  if (who === s.who) return;
  if (!payload.length) { s.peers.delete(who); return; }
  let text;
  try {
    text = dec.decode(await crypto.subtle.decrypt({name: 'AES-GCM', iv: payload.subarray(0, 12), additionalData: enc.encode(topic)},
                                                  s.key, payload.subarray(12)));
  } catch (e) { return; } /* not ours */
  const [ts, body] = text.split(' ');
  if (s !== cur) return;
  if (kind === 'on') {
    const was = there(s);
    s.peers.set(who, body === '1');
    if (was !== there(s)) { s.toPip(line()); s.changed(state()); }
  } else if (kind === 'm' && /^[0-9a-f]{16}$/.test(body) && now() - ts < (body.startsWith('67') ? GAME_OLD : HOUR)) {
    s.toPip('far ' + body);
  }
}

function received(s, data) {
  s.heard = Date.now();
  s.buf = join(s.buf, data);
  for (;;) {
    let len = 0, mul = 1, at = 1;
    for (;;) {
      if (at >= s.buf.length) return;
      const x = s.buf[at++];
      len += (x & 127) * mul; mul *= 128;
      if (!(x & 128)) break;
    }
    if (len > 4096) { s.ws.close(); return; }
    if (s.buf.length < at + len) return;
    const type = s.buf[0] >> 4, qos = s.buf[0] >> 1 & 3, body = s.buf.slice(at, at + len);
    s.buf = s.buf.slice(at + len);
    if (type === 2) { /* CONNACK */
      if (body[1]) { s.ws.close(); return; }
      s.up = true;
      write(s, packet(0x82, [0, 1], str(s.base + '+/+'), [0]));
      publish(s, 'on', '1');
      s.toPip('far off'); /* then on: Pip says where it is again, what it said into a broken link was lost */
      s.toPip(line());
      s.changed(state());
    } else if (type === 3) {
      const n = body[0] << 8 | body[1];
      const topic = dec.decode(body.subarray(2, 2 + n)), payload = body.subarray(2 + n + (qos ? 2 : 0));
      s.in = s.in.then(() => published(s, topic, payload)).catch(() => {});
    }
  }
}

async function open(s) {
  if (s !== cur) return;
  s.key = await crypto.subtle.importKey('raw', await sha('keypet far key ' + s.code), 'AES-GCM', false, ['encrypt', 'decrypt']);
  s.base = 'keypet/' + hex(await sha('keypet far topic ' + s.code)).slice(0, 24) + '/';
  const willTopic = s.base + s.who + '/on', will = await seal(s, willTopic, '0');
  if (s !== cur) return;
  const ws = s.ws = new WebSocket(BROKER, 'mqtt');
  ws.binaryType = 'arraybuffer';
  s.buf = new Uint8Array(0);
  s.peers.clear();
  s.heard = Date.now();
  ws.onopen = () => ws.send(packet(0x10, str('MQTT'), [4, 0x26, 0, 90], /* clean, a retained will, 90 s */
    str('kp' + s.who + hex(crypto.getRandomValues(new Uint8Array(4)))), str(willTopic), [will.length >> 8, will.length & 255], will));
  ws.onmessage = e => received(s, new Uint8Array(e.data));
  ws.onclose = () => {
    if (s.ws !== ws || s !== cur) return;
    s.up = false;
    s.toPip('far off');
    s.changed(state());
    setTimeout(() => open(s), 10000);
  };
}

function start({code, who, toPip, changed}) {
  if (cur && cur.code === code) return;
  stop();
  cur = {code, who, toPip, changed, peers: new Map(), up: false, ws: null, out: Promise.resolve(), in: Promise.resolve()};
  open(cur);
  changed(state());
}

/* forget: the code is given up, so what the broker keeps of ours goes too */
function stop(forget) {
  const s = cur;
  if (!s) return;
  cur = null;
  if (s.up) {
    if (forget) { publish(s, 'm', null); publish(s, 'on', null); }
    else publish(s, 'on', '0');
    s.toPip('far off');
  }
  s.out.then(() => { write(s, new Uint8Array([0xE0, 0])); if (s.ws) s.ws.close(); });
  s.changed(state());
}

/* my Pip's marker, to the friend */
const marker = m => { if (cur && cur.up && /^[0-9a-f]{16}$/.test(m)) publish(cur, 'm', m); };

setInterval(() => {
  const s = cur;
  if (!s || !s.ws || s.ws.readyState !== 1) return;
  if (Date.now() - s.heard > 75000) s.ws.close(); /* a dead connection: nothing back to our pings */
  else write(s, new Uint8Array([0xC0, 0]));
}, 30000);

globalThis.PipFar = {clean, newCode, shown, start, stop, marker, line, state};
})();
