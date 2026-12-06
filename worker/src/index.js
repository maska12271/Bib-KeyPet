/* The Cloudflare Worker behind «Спросить»: holds the Claude key as a secret, counts the day's questions in one Durable
   Object. What it does with a request is in ask.js; how to set it up in ../README.md. */
import Anthropic from '@anthropic-ai/sdk';
import { DurableObject } from 'cloudflare:workers';
import { giveBack, handle, take } from './ask.js';

export class Counter extends DurableObject {
  async take(user, day, userLimit, totalLimit) {
    const { state, ok, why, left } = take(await this.ctx.storage.get('day'), user, day, userLimit, totalLimit);
    await this.ctx.storage.put('day', state);
    return { ok, why, left };
  }

  async giveBack(user, day) {
    const state = giveBack(await this.ctx.storage.get('day'), user, day);
    if (state) await this.ctx.storage.put('day', state);
  }
}

export default {
  fetch(request, env) {
    return handle(request, env, {
      create: (params) => {
        // ANTHROPIC_BASE_URL is only for trying the Worker against a pretend Claude on this computer
        const client = new Anthropic({ apiKey: env.ANTHROPIC_API_KEY, baseURL: env.ANTHROPIC_BASE_URL || null, maxRetries: 1, timeout: 20000 }); // a search takes a while; the app waits 28 s
        return client.messages.create(params);
      },
      counter: env.COUNTER.get(env.COUNTER.idFromName('all')),
      today: () => new Date().toISOString().slice(0, 10),
    });
  },
};
