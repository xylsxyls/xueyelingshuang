'use strict'
const assert = require('node:assert/strict')
const crypto = require('node:crypto')
const { performance } = require('node:perf_hooks')
const A = require('../../CookWxTest/lib/wasmProject').load('cache/AccountProtocol')

// Ordinary Cook business through the real Account-composed Sender path.
// The caller owns the isolated databases and both clients' lifecycle.
async function run(client, createPeer, reporter) {
  const record = name => { reporter.report.cases.push({ name, pass: true }); reporter.save() }
  const request = async (who, url, data, ok = true) => {
    const response = await who.request({ url, method: data === undefined ? 'GET' : 'POST', data })
    assert.equal(response.statusCode, 200, url + ': ' + JSON.stringify(response.data))
    assert.equal(response.data.ok, ok, url + ': ' + JSON.stringify(response.data))
    return response.data
  }
  const call = (url, data, ok) => request(client, url, data, ok)
  const peer = createPeer()
  try {
    const me = client.snapshot().userId
    const stranger = await peer.signIn('peer_' + crypto.randomBytes(8).toString('hex'), crypto.randomBytes(16).toString('hex'), 'Peer', true)
    const other = stranger.account.userId
    const ids = []
    const began = performance.now()
    await Promise.all(Array.from({ length: 8 }, (_, i) => i % 2
      ? client.accountRequest(A.ACCOUNT_QUERY_STATE)
      : client.request({ url: '/api/auth/session', onPending: pending => ids.push(pending.requestId.join(':')) })))
    assert.equal(new Set(ids).size, 4)
    assert.equal(client.snapshot().userId, me)
    record('Overlapping direct Account and protected Cook RPC share one Sender, unique original IDs and authoritative identity (' + Math.round(performance.now() - began) + 'ms)')

    const initial = await call('/api/account')
    assert.ok(!(await call('/api/recipes')).recipes.some(recipe => recipe.id === 'cook_000006'))
    const joined = await call('/api/recipes/join', { recipeId: 'cook_000006' })
    assert.equal(joined.account.coins, initial.account.coins)
    assert.equal(joined.recipe.inMenu, true); assert.equal(joined.recipe.accessible, false)
    const purchase = await call('/api/recipes/purchase', { recipeId: 'cook_000006', idempotencyKey: 'same-gateway-purchase' })
    const twice = await call('/api/recipes/purchase', { recipeId: 'cook_000006', idempotencyKey: 'same-gateway-purchase' })
    assert.equal(purchase.account.coins, initial.account.coins - 18)
    assert.equal(twice.account.coins, purchase.account.coins); assert.equal(twice.recipe.accessible, true)
    await call('/api/recipes/menu/remove', { recipeId: 'cook_000006' }, false)
    record('Gateway menu opt-in is separate from entitlement; purchase is idempotent, charged once and cannot be removed')

    await call('/api/users/profile/update', { introduction: '厨'.repeat(20) })
    await call('/api/users/profile/update', { introduction: '厨'.repeat(21) }, false)
    const publicProfile = await request(peer, '/api/users/profile?userId=' + me)
    assert.equal(publicProfile.profile.introduction, '厨'.repeat(20))
    for (const key of ['coins', 'yuanbao', 'password', 'menuRecipeIds', 'favoriteVideoIds']) assert.equal(publicProfile.profile[key], undefined)
    record('Gateway biography persists with Unicode 20-character limit and public profile protects private assets')

    const task = (id, active, durationSeconds, stoveStarts = [], stoveEnds = []) => ({ id, title: id,
      detail: 'Operation ' + id, active, durationSeconds, preparationSeconds: active ? 0 : 5,
      stoveStarts, stoveEnds, safetyLevel: 'normal', backgroundWaitMode: 'watch' })
    let draftNumber = 0
    const draft = async (tasks, priceType) => (await call('/api/recipes/custom/save', { recipe: {
      schemaVersion: '1.0', id: 'untrusted-draft-' + (++draftNumber), title: 'Gateway draft', category: 'vegetable',
      priceType, priceAmount: priceType === 'free' ? 0 : 7, ingredients: [{ name: 'Potato', amount: '100克' }], tasks } })).recipe
    const submit = async recipe => (await call('/api/recipes/creation/submit', { recipeId: recipe.id, currentRevisionId: recipe.currentRevisionId })).recipe
    let paid = await draft([task('cut', true, 10)], 'coin')
    assert.ok(paid.id.startsWith('recipe_')); assert.equal(paid.status, 'draft'); assert.ok(!paid.reviewId)
    await request(peer, '/api/recipes/creation/detail?recipeId=' + paid.id, undefined, false)
    const original = paid.currentRevisionId
    paid = await submit(paid)
    assert.equal(paid.reviewState, 'pending'); assert.equal(paid.canSubmit, false)
    const resubmitted = await submit(paid)
    assert.equal(resubmitted.reviewId, paid.reviewId)
    assert.equal(resubmitted.changesRemaining, paid.changesRemaining)
    const editing = { recipeId: paid.id, currentRevisionId: paid.currentRevisionId, editorVersion: 2,
      steps: paid.tasks, priceType: paid.priceType, priceAmount: paid.priceAmount }
    assert.equal((await call('/api/recipes/creation/save', editing)).recipe.canSubmit, false)
    const changed = (await call('/api/recipes/creation/save', { ...editing, priceAmount: 9 })).recipe
    assert.equal(changed.canSubmit, true); assert.equal(changed.reviewId, paid.reviewId)
    await call('/api/recipes/creation/submit', { recipeId: paid.id, currentRevisionId: original }, false)
    await call('/api/recipes/reviews/decide', { reviewId: paid.reviewId, decision: 'approved' }, false)
    record('Gateway private draft save, immutable pending submission, no-op disabled state, price change, stale revision and review role checks')

    const first = await submit(await draft([task('wash', true, 8), task('boil', false, 20, [1], []), task('end', true, 6, [2], [1, 2])], 'free'))
    const second = await submit(await draft([task('start', true, 7, [2]), task('wait', false, 15), task('done', true, 5, [1], [1, 2])], 'free'))
    assert.notEqual(first.id, second.id)
    const plan = await call('/api/plan/start', { recipeIds: [first.id, second.id], stoveCount: 2 })
    assert.equal(plan.schedulingVersion, 2)
    for (const recipe of [first, second]) {
      let end = 0
      for (const step of recipe.tasks) {
        const stages = plan.timeline.filter(value => value.recipeId === recipe.id && value.sourceTaskId === step.id)
          .sort((a, b) => a.startSeconds - b.startSeconds)
        assert.equal(stages.length, step.active ? 1 : 2)
        assert.ok(stages[0].startSeconds >= end)
        if (!step.active) { assert.equal(stages[0].phase, 'prepare'); assert.equal(stages[0].durationSeconds, 5) }
        end = stages.at(-1).endSeconds
      }
    }
    const foreground = plan.timeline.filter(step => step.active).sort((a, b) => a.startSeconds - b.startSeconds)
    foreground.slice(1).forEach((step, i) => assert.ok(step.startSeconds >= foreground[i].endSeconds))
    for (const stoveCount of [0, 9, 1.5, '2']) await call('/api/plan/start', { recipeIds: [first.id], stoveCount }, false)
    assert.ok(first.tasks.every(step => step.voiceText === step.title + '。' + step.detail))
    record('Gateway free publication, stable unique recipes, ordered cooking phases, foreground serialization, physical stoves and complete narration')

    await call('/api/messages/send', { targetUserId: other, text: 'hello' }, false)
    await call('/api/follows/toggle', { targetUserId: other })
    await call('/api/messages/send', { targetUserId: other, text: 'hello' })
    let inbox = await request(peer, '/api/messages/list')
    const muted = inbox.messages.find(message => message.type === 'chat' && message.fromUserId === me)
    assert.ok(muted); assert.equal(muted.muted, true); assert.equal(muted.read, false)
    await request(peer, '/api/follows/toggle', { targetUserId: me })
    assert.equal((await call('/api/users/profile?userId=' + other)).profile.friend, true)
    await call('/api/messages/send', { targetUserId: other, text: 'friend hello' })
    inbox = await request(peer, '/api/messages/list')
    assert.ok(inbox.messages.some(message => message.type === 'chat' && message.fromUserId === me && !message.muted && !message.read))
    await request(peer, '/api/messages/read', { targetUserId: me })
    assert.ok((await request(peer, '/api/messages/conversation?userId=' + me)).messages.every(message => message.read))
    await call('/api/follows/toggle', { targetUserId: other })
    assert.equal((await call('/api/users/profile?userId=' + other)).profile.friend, false)
    record('Gateway follow-dependent messages, gray muted and red friend badges, read state and mutual-follow removal persist in real storage')
  } finally { peer.dispose() }
}
module.exports = { run }