'use strict';

// Node host only. Queue operations, FIFO oracles and timed loops stay inside C++/Wasm.
const fs = require('fs');
const path = require('path');
const crypto = require('crypto');
const childProcess = require('child_process');
const root = path.resolve(__dirname, '../../..');
const temporary = path.join(root, 'src/temp/LockFreeQueueTest');
const core = [1, 2, 3, 4, 6, 7, 8, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21,
    25, 26, 27, 28, 29, 30, 31, 32, 34, 36, 37, 39, 41, 42, 43, 44, 45, 47, 48, 49, 50];
const single = [1, 3, 6, 8, 10, 11, 12, 13, 14, 15, 20, 32, 34, 39, 41, 44, 45, 47, 48, 49, 50];

/** Match case 44 checkpoints inside this test's lifetime, including early exits.
 * @param {string} text Transcript from one isolated core process
 * @returns {{valid:boolean, last:string}} Completion verdict and last matching checkpoint
 */
function progressStages(text) {
    const stages = ['initialized', 'pushed', 'popped', 'empty', 'reconfigured', 'rejected', 'recovered'];
    let index = 0, active = false, complete = false;
    // Build the result only at return so an interrupted process retains its last checkpoint.
    const status = valid => ({valid, last: index ? stages[index - 1] : ''});
    for (const line of text.split(/\r?\n/)) {
        if (/^BEGIN id=44 /.test(line)) {
            if (active || complete) return status(false);
            active = true;
        } else if (/^\s*PROGRESS_STAGE\b/.test(line)) {
            if (!active || index >= stages.length || line !== 'PROGRESS_STAGE ' + stages[index]) return status(false);
            ++index;
        } else if (active && /^(?:BEGIN|PASS|FAIL)\b/.test(line)) {
            if (!/^PASS id=44 /.test(line) || index !== stages.length) return status(false);
            active = false;
            complete = true;
        }
    }
    return status(complete);
}

/** Reject malformed or duplicate protocol lines before matching case-specific evidence.
 * @param {string} text Complete stdout/stderr transcript of one child
 * @param {string} name Case group selected for this child
 * @returns {boolean} Whether control lines match the exact C++ protocol
 */
function controlLines(text, name) {
    const counts = {TARGET: 0, WASM_THREADS: 0, SUMMARY: 0, NOTIFICATION: 0};
    const pass = name === 'core' ? /^PASS id=[1-9]\d* elapsed_ns=\d+$/ :
        (name === 'headers' || name === 'notification' ? /^PASS id=[1-9]\d* scope=queue_snapshot_adapter_only$/ :
            /^PASS id=[1-9]\d*$/);
    let passed = false;
    for (const line of text.split(/\r?\n/)) {
        const tag = line.match(/^\s*(TARGET|WASM_THREADS|SUMMARY|NOTIFICATION|PASS|FAIL|CHECK_FAIL|HARNESS_FAIL|EXCEPTION)\b/);
        if (!tag) continue;
        if (['FAIL', 'CHECK_FAIL', 'HARNESS_FAIL', 'EXCEPTION'].includes(tag[1])) return false;
        if (tag[1] === 'PASS') {
            if (!pass.test(line)) return false;
            passed = true;
        } else {
            ++counts[tag[1]];
        }
    }
    const expected = name === 'core' ? 1 : 0;
    return passed && counts.TARGET === 1 && counts.WASM_THREADS === expected && counts.SUMMARY === expected &&
        counts.NOTIFICATION === (name === 'notification' ? 1 : 0);
}

/** 校验键值对结构，不能让重复的键覆盖前一次的结果。
 * @param {string[]} tokens 当前行去掉记录类型后的字段
 * @returns {object|null} 字段表或无效标记
 */
function recordFields(tokens) {
    const fields = Object.create(null);
    for (const token of tokens) {
        const parts = token.split('=');
        if (parts.length !== 2 || !parts[0] || !parts[1] || parts[0] in fields) return null;
        fields[parts[0]] = parts[1];
    }
    return fields;
}

/** 仅接受准确可表示的非负十进制整数。
 * @param {string} value 原始记录值
 * @returns {boolean} 字段是否有效
 */
function unsigned(value) {
    return /^\d+$/.test(value) && Number.isSafeInteger(Number(value));
}

/** 核对每个线程压力用例的两段配置、资源、时长和所属的起止记录。
 * @param {string} text 核心程序原始输出
 * @param {number[]} ids 本轮请求的用例编号
 * @returns {boolean} 各段证据是否齐全
 */
function steadyWindows(text, ids) {
    const pending = new Set(ids.filter(id => [18, 25, 36, 37].includes(id)));
    let id = 0, windows = 0, ns = 0, samples = 0, sampleNs = -1, received = 0, allocations = 2;
    for (const line of text.split(/\r?\n/)) {
        if (!/^\s*(?:BEGIN|PASS|STEADY|STEADY_SAMPLE)\b/.test(line)) continue;
        const [tag, ...tokens] = line.trimEnd().split(/\s+/);
        if (!line.startsWith(tag + ' ')) return false;
        if (tag === 'BEGIN') {
            if (id) return false;
            const next = Number((line.match(/^BEGIN id=(\d+) /) || [])[1]);
            if (pending.has(next)) id = next;
            continue;
        }
        const f = recordFields(tokens);
        if (!f) return false;
        if (tag === 'PASS') {
            if (!id) continue;
            if (Number(f.id) !== id || windows !== 2 || !unsigned(f.elapsed_ns) || Number(f.elapsed_ns) < ns) return false;
            pending.delete(id);
            id = windows = ns = 0;
            continue;
        }
        const prefix = (id === 25 || id === 36) && windows === 1;
        const large = id === 37 || prefix;
        const capacity = large ? 8192 : 256;
        if (!id || windows >= 2 || !unsigned(f.allocations) || f.allocations < allocations || f.allocations > 70 ||
            !unsigned(f.retained_bytes) || !Number(f.retained_bytes) || !unsigned(f.received) ||
            Number(f.received) < received || f.resource_probe !== 'unavailable') return false;
        if (tag === 'STEADY_SAMPLE') {
            if (f.index !== String(samples++) || !unsigned(f.elapsed_ns) || f.elapsed_ns >= 11e9 ||
                (sampleNs < 0 ? f.elapsed_ns >= 10e9 : f.elapsed_ns < sampleNs + 10e9) ||
                f.capacity !== String(capacity)) return false;
            allocations = Number(f.allocations);
            sampleNs = Number(f.elapsed_ns);
            received = Number(f.received);
            continue;
        }
        const bound = (id === 18 || id === 37) ? windows : Number(id === 36);
        if (tag !== 'STEADY' || sampleNs < 0 || f.observations !== String(samples) ||
            f.active_ns >= sampleNs + 10e9 || f.seconds !== '1' || !unsigned(f.active_ns) ||
            f.active_ns < 1e9 || f.active_ns >= 11e9 || f.received < 8 || f.producer_context !== String(bound) ||
            f.positive_threshold !== String(Number(id === 18)) || f.prefix_pool !== String(Number(large)) ||
            !unsigned(f.prefix_calls) || (prefix ? f.prefix_calls * 64 < f.received : Number(f.prefix_calls) !== 0) ||
            f.used_nodes !== '1' || f.free_nodes !== String(capacity - 1) || f.retired_nodes !== '0' ||
            f.active_producers !== '0' || f.producer_failed !== '0' || f.data_and_resource_valid !== '1') return false;
        ns += Math.max(Number(f.active_ns), sampleNs);
        allocations = 2;
        ++windows;
        samples = 0;
        sampleNs = -1;
        received = 0;
    }
    return !id && !pending.size;
}

/** 同时检查通知数量、有限等待实耗和超时未消耗许可。
 * @param {string} text 通知集成程序输出
 * @returns {boolean} 通知记录是否唯一有效
 */
function notificationEvidence(text) {
    const rows = text.match(/^NOTIFICATION\b.*$/gm) || [];
    if (rows.length !== 1) return false;
    const match = rows[0].trimEnd().match(/^NOTIFICATION received=6000 wake_permits=191 coalesced_batch=32 finite_wait_ms=5 waited_ns=(\d+) committed=0 valid=1$/);
    return !!match && unsigned(match[1]) && Number(match[1]) >= 4000000;
}

/** Check that each requested Wasm benchmark scenario produced its own evidence.
 * @param {string} suite Backlog, pool, or wave workload name
 * @param {string} log Output from a single invocation of the C++ workload
 * @returns {boolean} Whether every expected scenario and phase completed exactly once
 */
function measuredScenarios(suite, log) {
    const pending = new Set();
    const started = new Set();
    const capacities = new Map();
    if (suite !== 'backlog') pending.add('benchmark');
    if (suite === 'backlog') {
        for (const count of [1, 1024, 65536, 262144]) {
            pending.add(`backlog/${count}`);
            pending.add(`latency/${count}`);
        }
    } else if (suite === 'pools') {
        for (const name of ['default_zero', 'default_positive', 'finite_fixed_zero', 'finite_fixed_positive',
            'finite_proportional', 'shrink_regrow_zero', 'shrink_regrow_positive']) {
            const shrink = name.startsWith('shrink_regrow_');
            const items = name.startsWith('default_') ? 32768 : 4095;
            for (let cycle = 0; cycle < (shrink ? 8 : 4); ++cycle) {
                const id = `${name}/${shrink || cycle === 0 ? 'growth' : 'reuse'}/${cycle}`;
                pending.add(`${id}/full`);
                if (shrink) pending.add(`${id}/shrunk`);
                pending.add(`${id}/result/${items}`);
                for (const op of ['push', 'pop']) pending.add(`${id}/${op}/${Math.ceil(items / 64)}`);
                pending.add(`${id}/reclaim`);
                if (shrink) pending.add(`${id}/shrink`);
            }
        }
        for (const threshold of [0, 1]) {
            for (const producers of [1, 4, 16]) {
                const id = `bounded${threshold}_p${producers}/pressure/0`;
                pending.add(`${id}/full`);
                pending.add(`${id}/result/200000`);
                pending.add(`${id}/push_including_retry/${producers * Math.ceil(200000 / producers / 64)}`);
                pending.add(`${id}/reclaim`);
            }
        }
    } else {
        for (const threshold of [0, 8]) {
            for (const producers of [1, 2, 4, 8, 16]) {
                const id = `wave750_t${threshold}_p${producers}`;
                pending.add(`${id}/result/1182148`);
                pending.add(`${id}/push/${4 * (producers * Math.ceil(500 / producers / 64) + 4608)}`);
                pending.add(`${id}/pop/${Math.ceil(1182148 / 64)}`);
                for (let cycle = 0; cycle < 4; ++cycle) {
                    for (let phase = 0; phase < 3; ++phase) {
                        pending.add(`${id}/${cycle}/${phase}/${phase === 0 ? 1000 : 500}`);
                    }
                }
            }
        }
    }
    let id = '';
    let requiredGrowth = 0, policyGrows = 0, fullBytes = 0, fullAllocations = 0, minimumCalls = 0;
    let previousPolicy = '', previousCycle = -1;
    let firstPop = 0;
    let step = 0, grows = 0, peak = 0, lastCapacity = 0;
    for (const line of log.split(/\r?\n/)) {
        const [tag, ...tokens] = line.trim().split(/\s+/);
        if (!['BENCH', 'POLICY_POOL', 'BACKLOG', 'LATENCY', 'POLICY', 'WAVE', 'POLICY_RESULT', 'WAVE_RESULT',
            'MAINTENANCE', 'WAVE_STAGE'].includes(tag)) continue;
        if (!line.startsWith(tag + ' ')) return false;
        const fields = recordFields(tokens);
        if (!fields) return false;
        // Configuration rows declare items. Only the two result tags report operations.
        const operationRow = tag === 'POLICY_RESULT' || tag === 'WAVE_RESULT';
        if (('operations' in fields) !== operationRow || ('items' in fields) !== (tag === 'POLICY')) return false;
        // A zero-duration individual sample is legal on a coarse host clock.
        const ticks = key => unsigned(fields[key]);
        if (tag === 'BENCH') {
            if (!pending.delete('benchmark') || fields.variant !== '1' || fields.profile !== '0' ||
                fields.pure_items !== '4000000' || fields.concurrent_items !== '1000000') return false;
        } else if (tag === 'POLICY_POOL') {
            const after = capacities.has(id);
            const required = id.startsWith('default_') ? 65536 : (id.startsWith('bounded') ? 256 : 4096);
            if (fields.active !== '0' || fields.reserved !== '0' || fields.retired !== '0' || fields.pending !== '0' ||
                !['capacity', 'used', 'free', 'retained_bytes', 'allocations', 'retries'].every(ticks) ||
                Number(fields.used) < 1 || ((after || required === 256) && fields.used !== '1') ||
                Number(fields.used) + Number(fields.free) !== Number(fields.capacity) ||
                fields.peak !== String(required) || Number(fields.retained_bytes) < 1 ||
                fields.grows !== String(policyGrows) || Number(fields.allocations) < minimumCalls ||
                (required === 256 && Number(fields.allocations) > 2 + 4 * 1024 + 4) ||
                (id.includes('/reuse/') && (Number(fields.allocations) !== fullAllocations || Number(fields.retained_bytes) !== fullBytes)) ||
                !pending.delete(id + (after ? '/shrunk' : '/full')) ||
                Number(fields.capacity) !== (after ? -capacities.get(id) : required)) return false;
            if (after && (Number(fields.retained_bytes) >= fullBytes || Number(fields.allocations) !== fullAllocations)) return false;
            if (!after) {
                fullBytes = Number(fields.retained_bytes);
                fullAllocations = Number(fields.allocations);
            }
            capacities.set(id, Number(fields.capacity));
        } else if (tag === 'BACKLOG') {
            id = fields.count;
            if (fields.valid !== '1' || !ticks('first_pop_ns') || !pending.delete('backlog/' + id)) return false;
            firstPop = Number(fields.first_pop_ns);
        } else if (tag === 'LATENCY') {
            const percentiles = ['p50_ns', 'p95_ns', 'p99_ns', 'max_ns'];
            if (!ticks('samples') || Number(fields.samples) === 0 ||
                !percentiles.every((key, i) => ticks(key) &&
                    (i === 0 || Number(fields[percentiles[i - 1]]) <= Number(fields[key])))) return false;
            if (suite === 'backlog' && (fields.operation !== 'pop_backlog' || fields.samples !== id ||
                Number(fields.max_ns) < firstPop ||
                (id === '1' && !percentiles.every(key => Number(fields[key]) === firstPop)) ||
                !pending.delete('latency/' + id))) return false;
            if (suite !== 'backlog' && (!['push', 'pop', 'push_including_retry'].includes(fields.operation) ||
                !pending.delete(`${id}/${fields.operation}/${fields.samples}`))) return false;
        } else if (tag === 'POLICY') {
            id = `${fields.case}/${fields.phase}/${fields.cycle}`;
            const bounded = id.startsWith('bounded');
            const growth = id.startsWith('finite_fixed') ? 1 : id.startsWith('finite_proportional') ? 2 :
                id.startsWith('shrink_regrow') ? 3 : 0;
            const threshold = bounded ? Number(id.startsWith('bounded1')) : (id.includes('_positive') || growth === 2 ? 8 : 0);
            if (fields.threshold !== String(threshold) || fields.growth_policy !== String(growth) ||
                fields.finite_limit !== String(bounded ? 256 : (growth ? 4096 : -1))) return false;
            requiredGrowth = 0;
            if (fields.phase === 'growth') {
                requiredGrowth = growth === 1 ? 16 : 10;
                if (growth === 3) {
                    const previous = fields.cycle === '0' ? 64 :
                        capacities.get(fields.case + '/growth/' + (Number(fields.cycle) - 1));
                    if (!(previous >= 64 && previous <= 576)) return false;
                    requiredGrowth = Math.ceil((4096 - previous) / 512);
                }
            }
            if (fields.cycle !== '0' && (previousPolicy !== fields.case || Number(fields.cycle) !== previousCycle + 1)) return false;
            previousPolicy = fields.case;
            previousCycle = Number(fields.cycle);
            minimumCalls = (fields.cycle === '0' ? 2 : fullAllocations) + requiredGrowth;
            policyGrows = (fields.cycle === '0' ? 0 : policyGrows) + requiredGrowth;
            if (suite !== 'pools' || started.has(id) || !pending.has(`${id}/result/${fields.items}`)) return false;
            started.add(id);
        } else if (tag === 'WAVE') {
            id = fields.case;
            step = grows = peak = 0;
            lastCapacity = 750;
            if (fields.threshold !== (id && id.includes('_t8_') ? '8' : '0') || fields.maximum !== '1500' ||
                fields.initial !== '750' || fields.peak_items !== '1000' || fields.valley_items !== '500' ||
                fields.grow_step !== '128' || fields.cycles !== '4' || fields.idle_ms !== '10' ||
                fields.owner_interval_ms !== '1' || fields.owner_budget !== '64') return false;
            if (suite !== 'wave' || started.has(id) || !pending.has(`${id}/result/1182148`)) return false;
            started.add(id);
        } else if (tag === 'WAVE_STAGE') {
            if (!ticks('grows') || Number(fields.grows) < Math.max(1, grows) ||
                Number(fields.cycle) * 3 + Number(fields.phase) !== step++) return false;
            const capacity = Number(fields.capacity);
            if (suite !== 'wave' || !ticks('capacity') || capacity < Math.max(750, Number(fields.backlog) + 1) ||
                Number(fields.grows) - grows < Math.ceil((capacity - lastCapacity) / 128) ||
                capacity > 1500 || !pending.delete(`${id}/${fields.cycle}/${fields.phase}/${fields.backlog}`)) return false;
            grows = Number(fields.grows);
            lastCapacity = capacity;
            peak = Math.max(peak, capacity);
        } else {
            const key = tag === 'MAINTENANCE' ? fields.phase : 'result/' + fields.operations;
            if (tag === 'MAINTENANCE' && !['reclaim', 'shrink'].includes(key)) return false;
            if (tag !== 'MAINTENANCE' && (fields.allocation_tracking !== 'disabled' ||
                'allocations' in fields || 'allocated_bytes' in fields)) return false;
            if (tag === 'WAVE_RESULT' && (Number(fields.elapsed_ns) >= 60000000000 || fields.timed_pushes !== '1181648' || fields.timed_pops !== '1182148' ||
                step !== 12 || !ticks('peak_capacity') || Number(fields.peak_capacity) < peak ||
                Number(fields.peak_capacity) > 1500 || !ticks('explicit_maintenance_calls') || !ticks('explicit_released') ||
                Number(fields.explicit_released) + (lastCapacity - 750) > grows * 128 ||
                !ticks('explicit_maintenance_ns') || Number(fields.explicit_maintenance_ns) > Number(fields.elapsed_ns) ||
                Number(fields.explicit_maintenance_calls) * 1000000 > Number(fields.elapsed_ns) ||
                (Number(fields.explicit_maintenance_calls) > 0 && Number(fields.explicit_maintenance_ns) > Number(fields.elapsed_ns) - 1000000) ||
                (Number(fields.explicit_maintenance_calls) === 0 && (Number(fields.explicit_released) !== 0 ||
                    Number(fields.explicit_maintenance_ns) !== 0)))) return false;
            if ((tag === 'WAVE_RESULT' || (tag === 'POLICY_RESULT' && id.startsWith('bounded'))) &&
                (fields.retry_metrics_available !== '0' || 'rejected_retries' in fields || 'capacity_rejections' in fields)) return false;
            if (tag === 'POLICY_RESULT' && (!ticks('grow_delta') || Number(fields.grow_delta) !== requiredGrowth ||
                (id.startsWith('bounded') && (Number(fields.elapsed_ns) >= 30000000000 ||
                    !ticks('producer_elapsed_ns') || !ticks('consumer_elapsed_ns') || !ticks('first_pop_ns') ||
                    Number(fields.first_pop_ns) >= Number(fields.producer_elapsed_ns) ||
                    Number(fields.first_pop_ns) > Number(fields.consumer_elapsed_ns) || Number(fields.consumer_elapsed_ns) <= 0 ||
                    Math.max(Number(fields.producer_elapsed_ns), Number(fields.consumer_elapsed_ns)) !== Number(fields.elapsed_ns))) ||
                !(Number(fields.items_per_second) > 0) ||
                Math.abs(Number(fields.items_per_second) * Number(fields.elapsed_ns) / (Number(fields.operations) * 1e9) - 1) > 1e-5)) return false;
            if (key === 'shrink') {
                const after = Number(fields.after_capacity);
                if (!ticks('released') || !ticks('before_capacity') || !ticks('after_capacity') || after < 64 || after > 576 ||
                    Number(fields.before_capacity) !== capacities.get(id) ||
                    Number(fields.released) !== capacities.get(id) - after) return false;
                capacities.set(id, -after);
            }
            if (!ticks('elapsed_ns') || (tag !== 'MAINTENANCE' && Number(fields.elapsed_ns) === 0) ||
                (tag === 'WAVE_RESULT') !== (suite === 'wave') ||
                fields.valid !== '1' || !pending.delete(id + '/' + key)) return false;
        }
    }
    return pending.size === 0;
}

/** Check the latency oracle using synthetic evidence, without running a benchmark. */
function selfTest() {
    let valid = 0, invalid = 0;
    // 每个样本按实际执行次数记账，新增反例不再手工改总数。
    function verify(actual, expected, message) {
        if (Boolean(actual) !== expected) throw new Error(message);
        if (expected) ++valid;
        else ++invalid;
    }
    const rows = [1, 1024, 65536, 262144].map(n => `BACKLOG count=${n} first_pop_ns=0 valid=1\n` +
        `LATENCY operation=pop_backlog samples=${n} p50_ns=0 p95_ns=${n === 1 ? 0 : 1}` +
        ` p99_ns=${n === 1 ? 0 : 2} max_ns=${n === 1 ? 0 : 3}`).join('\n');
    verify(measuredScenarios('backlog', rows), true, 'Valid latency evidence rejected');
    for (const [from, to] of [[' first_pop_ns=0', ''], [' max_ns=3', ''], ['samples=1 ', 'samples=2 '],
        ['p99_ns=2', 'p99_ns=-1'], ['p99_ns=2', 'p99_ns=NaN'], ['p50_ns=0', 'p50_ns=2'],
        ['p99_ns=2', 'p99_ns=2 p99_ns=2'], ['max_ns=3', 'max_ns=9007199254740992'],
        ['max_ns=0', 'max_ns=1'], ['first_pop_ns=0', 'first_pop_ns=9']]) {
        verify(measuredScenarios('backlog', rows.replace(from, to)), false, 'Invalid evidence accepted: ' + to);
    }
    // Generate complete synthetic evidence without running or timing the queue.
    const latency = (op, n) => `LATENCY operation=${op} samples=${n} p50_ns=1 p95_ns=1 p99_ns=1 max_ns=1\n`;
    const bench = 'BENCH variant=1 profile=0 pure_items=4000000 concurrent_items=1000000\n';
    let pools = bench, wave = bench;
    const snapshot = (capacity, total) => `POLICY_POOL active=0 reserved=0 capacity=${capacity} used=1 free=${capacity - 1}` +
        ` retired=0 pending=0 peak=${capacity === 64 ? 4096 : capacity} retained_bytes=${capacity === 64 ? 65536 : 2097152} grows=${total} allocations=${total + 2} retries=0\n`;
    for (const [name, threshold, growth] of [['default_zero', 0, 0], ['default_positive', 8, 0],
        ['finite_fixed_zero', 0, 1], ['finite_fixed_positive', 8, 1], ['finite_proportional', 8, 2],
        ['shrink_regrow_zero', 0, 3], ['shrink_regrow_positive', 8, 3]]) {
        const items = growth ? 4095 : 32768;
        for (let i = 0; i < (growth === 3 ? 8 : 4); ++i) {
            pools += `POLICY case=${name} phase=${i && growth !== 3 ? 'reuse' : 'growth'} cycle=${i} items=${items}` +
                ` threshold=${threshold} growth_policy=${growth} finite_limit=${growth ? 4096 : -1}\n` +
                `POLICY_RESULT operations=${items} elapsed_ns=1000000000 items_per_second=${items} grow_delta=${growth === 3 ? 8 : (i ? 0 : (growth === 1 ? 16 : 10))} allocation_tracking=disabled valid=1\n` +
                latency('push', growth ? 64 : 512) + latency('pop', growth ? 64 : 512) + snapshot(growth ? 4096 : 65536, growth === 3 ? 8 * (i + 1) : (growth === 1 ? 16 : 10)) +
                'MAINTENANCE phase=reclaim elapsed_ns=0 valid=1\n';
            if (growth === 3) pools += 'MAINTENANCE phase=shrink elapsed_ns=1 valid=1 before_capacity=4096 after_capacity=64 released=4032\n' + snapshot(64, 8 * (i + 1));
        }
    }
    for (const t of [0, 1]) {
        for (const p of [1, 4, 16]) {
            pools += `POLICY case=bounded${t}_p${p} phase=pressure cycle=0 threshold=${t} growth_policy=0 finite_limit=256 items=200000\n` +
                'MAINTENANCE phase=reclaim elapsed_ns=0 valid=1\nPOLICY_RESULT operations=200000 elapsed_ns=1000000000 items_per_second=200000 grow_delta=0 producer_elapsed_ns=900000000 consumer_elapsed_ns=1000000000 first_pop_ns=400000000 allocation_tracking=disabled retry_metrics_available=0 valid=1\n' +
                latency('push_including_retry', p * Math.ceil(3125 / p)) + snapshot(256, 0);
        }
        for (const p of [1, 2, 4, 8, 16]) {
            wave += `WAVE case=wave750_t${8 * t}_p${p} threshold=${8 * t} initial=750 peak_items=1000 valley_items=500 maximum=1500` +
                ' grow_step=128 idle_ms=10 owner_interval_ms=1 owner_budget=64 cycles=4\n';
            for (let i = 0; i < 12; ++i) {
                wave += `WAVE_STAGE cycle=${Math.floor(i / 3)} phase=${i % 3} backlog=${i % 3 ? 500 : 1000} capacity=1134 grows=3\n`;
            }
            wave += 'WAVE_RESULT operations=1182148 timed_pushes=1181648 timed_pops=1182148 elapsed_ns=1000001 allocation_tracking=disabled retry_metrics_available=0 valid=1 explicit_maintenance_calls=1 explicit_maintenance_ns=1 explicit_released=0 peak_capacity=1134\n' +
                latency('push', p === 16 ? 18496 : 18464) + latency('pop', 18472);
        }
    }
    for (const [suite, log, keys] of [['pools', pools, ['released', 'growth_policy', 'grow_delta', 'items_per_second', 'capacity', 'retry_metrics_available',
        'used', 'free', 'retired', 'pending', 'peak', 'grows', 'allocations', 'retained_bytes', 'retries']],
        ['wave', wave, ['threshold', 'idle_ms', 'backlog', 'peak_items', 'grows', 'peak_capacity',
            'explicit_maintenance_calls', 'explicit_released', 'explicit_maintenance_ns', 'retry_metrics_available']]]) {
        verify(measuredScenarios(suite, log), true, 'Valid fixture rejected: ' + suite);
        for (const replacement of ['items=0 operations=', 'items=']) {
            verify(measuredScenarios(suite, log.replace('operations=', replacement)), false, 'Ambiguous workload count accepted: ' + suite);
        }
        for (const key of [...keys, 'variant', 'samples', 'p95_ns', 'allocation_tracking']) {
            verify(measuredScenarios(suite, log.replace(key + '=', 'missing=')), false, 'Missing ' + key);
        }
    }
    const invalidValley = wave.replace('phase=1 backlog=500 capacity=1134', 'phase=1 backlog=500 capacity=1006');
    verify(invalidValley === wave || measuredScenarios('wave', invalidValley), false, 'Capacity rebound without growth');
    const reuse = pools.indexOf('allocations=12', pools.indexOf('POLICY case=default_zero phase=reuse'));
    for (const bad of [pools.replace('used=1 free=63 ', 'used=2 free=62 '),
        pools.slice(0, reuse) + pools.slice(reuse).replace('allocations=12', 'allocations=13'),
        pools.replace(snapshot(65536, 10), snapshot(32769, 10)), pools.replace('grow_delta=16', 'grow_delta=2'), pools.replace('grow_delta=10', 'grow_delta=0'),
        pools.replace(snapshot(64, 8), snapshot(64, 8).replace('retained_bytes=65536', 'retained_bytes=2097152')),
        pools.replace(snapshot(64, 8), snapshot(64, 8).replace('allocations=10', 'allocations=11')),
        pools.replace('first_pop_ns=400000000', 'first_pop_ns=900000000'),
        pools.replace('consumer_elapsed_ns=1000000000', 'consumer_elapsed_ns=999999999'),
        pools.replace('used=1 free=255', 'used=2 free=254'),
        pools.replace(snapshot(256, 0), snapshot(256, 0).replace('allocations=2 ', 'allocations=4103 ')),
        pools.replace('grow_delta=0', 'grow_delta=1'), pools.replace('items_per_second=200000 grow_delta=0', 'items_per_second=200000 grow_delta=1'),
        pools.replace('elapsed_ns=1000000000 items_per_second=200000', 'elapsed_ns=30000000000 items_per_second=6666.67')]) {
        verify(bad === pools || measuredScenarios('pools', bad), false, 'Invalid growth or pressure evidence');
    }
    verify(measuredScenarios('pools', pools + ' ' + latency('push', 512)), false, 'Indented latency accepted');
    const target = 'TARGET pointer_bytes=4 config=Release threads=1\n';
    const good = target + 'WASM_THREADS enabled=1\nPASS id=1 elapsed_ns=12\nSUMMARY executed=1 failed=0\n';
    const header = target + 'PASS id=23 scope=queue_snapshot_adapter_only\n';
    verify(controlLines(good, 'core'), true, 'Valid control records');
    verify(controlLines(header, 'headers'), true, 'Valid header records');
    for (const bad of [good.replace('id=1', 'id=1 id=2'), good + 'SUMMARY executed=0 failed=1 extra=x\n',
        good + 'WASM_THREADS enabled=0 extra=x\n', good + 'TARGET pointer_bytes=8 extra=x\n', good + ' FAIL id=1\n',
        good + 'CHECK_FAIL line=3\n', good + 'EXCEPTION unknown\n', good + 'HARNESS_FAIL\n']) {
        verify(controlLines(bad, 'core'), false, 'Conflict in core evidence');
    }
    verify(controlLines(header.replace('id=23', 'id=23 valid=2'), 'headers'), false, 'Invalid integration evidence');
    for (const bad of ['capacity=1000 grows=3', 'capacity=1134 grows=2']) {
        verify(measuredScenarios('wave', wave.replace('capacity=1134 grows=3', bad)), false, 'Invalid wave capacity');
    }
    const stages = 'BEGIN id=44 name=progress\n' +
        'initialized pushed popped empty reconfigured rejected recovered'.split(' ').map(s => 'PROGRESS_STAGE ' + s + '\n').join('') +
        'PASS id=44 elapsed_ns=5\n';
    verify(progressStages(stages).valid, true, 'Missing valid progress evidence');
    const truncated = stages.slice(0, stages.indexOf('PROGRESS_STAGE popped'));
    if (progressStages(truncated).last !== 'pushed') throw new Error('Lost interruption checkpoint');
    for (const bad of [truncated, stages.replace('PROGRESS_STAGE empty\n', ''), stages.replace('empty', 'popped'),
        stages + 'PROGRESS_STAGE recovered\n', stages + stages, stages.replace('pushed', 'recovered')]) {
        verify(progressStages(bad).valid, false, 'Invalid progress checkpoints accepted');
    }
    for (const name of ['explicit_maintenance_ns', 'explicit_maintenance_calls']) {
        verify(measuredScenarios('wave', wave.replace(name + '=1 ', name + '=2 ')), false, 'Impossible maintenance accepted');
    }
    verify(measuredScenarios('wave', wave.replace('elapsed_ns=1000001 ', 'elapsed_ns=60000000000 ')), false, 'Wave timeout accepted');
    const steady = 'BEGIN id=25 name=steady\n' + [0, 1].map(i => {
        const resources = ' received=80 retained_bytes=8192 allocations=2 resource_probe=unavailable';
        return 'STEADY_SAMPLE index=0 elapsed_ns=0 capacity=' + (i ? 8192 : 256) + resources + '\n' +
            'STEADY observations=1 producer_context=0 seconds=1 active_ns=1000000000 positive_threshold=0 prefix_pool=' + i +
            ' prefix_calls=' + (i * 2) + ' used_nodes=1 free_nodes=' + (i ? 8191 : 255) +
            ' retired_nodes=0 active_producers=0 producer_failed=0 data_and_resource_valid=1' + resources + '\n';
    }).join('') + 'PASS id=25 elapsed_ns=2000000000\n';
    verify(steadyWindows(steady, [25]), true, 'Valid steady windows rejected');
    for (const bad of [steady.replace(/^STEADY .*\n/m, ''), steady.replace(/^STEADY_SAMPLE.*\n/m, ''),
        steady.replace('prefix_pool=1', 'prefix_pool=0'), steady.replace('prefix_calls=2', 'prefix_calls=1'),
        steady.replace('active_ns=1000000000', 'active_ns=1'), steady.replace('elapsed_ns=2000000000', 'elapsed_ns=1'),
        steady.replace('observations=1', 'observations=2'), steady.replace('index=0', 'index=1'),
        steady.replace('allocations=2', 'allocations=3'), steady.replace('elapsed_ns=0', 'elapsed_ns=10999000000'),
        steady.replace('producer_context=0', 'producer_context=1'), steady + steady]) {
        verify(steadyWindows(bad, [25]), false, 'Invalid steady windows accepted');
    }
    const wake = 'NOTIFICATION received=6000 wake_permits=191 coalesced_batch=32 finite_wait_ms=5 waited_ns=5000000 committed=0 valid=1';
    verify(notificationEvidence(wake), true, 'Valid notification rejected');
    for (const bad of [wake.replace('5000000', '1'), wake.replace('committed=0', 'committed=1'), wake + '\n' + wake]) {
        verify(notificationEvidence(bad), false, 'Invalid finite wait accepted');
    }
    verify(measuredScenarios('wave', wave.replace('explicit_released=0', 'explicit_released=1')), false, 'Impossible cumulative release accepted');
    console.log(`PASS Wasm evidence checks: ${valid} valid, ${invalid} invalid fixtures`);
}

/** Run isolated Wasm cases, validate their evidence, and retain logs on failure
 * @returns {void} Throws when arguments, execution, or result evidence are invalid
 */
function main() {
    const options = {};
    const input = process.argv.slice(2);
    if (input.length === 1 && input[0] === '--self-test') return selfTest();
    if (input.length === 1 && input[0] === '--help') {
        console.log('node run_wasm.js --build NATIVE_OR_PTHREAD_WASM_BUILD --batch UNIQUE_NAME --threads on|off [--scope core|all] [--bits 32|64] [--config NAME]');
        return;
    }
    for (let i = 0; i < input.length; i += 2) {
        const key = input[i];
        if (!['--build', '--batch', '--threads', '--scope', '--bits', '--config'].includes(key) || options[key] !== undefined || !input[i + 1]) {
            throw new Error('Unknown/duplicate option or missing value: ' + key);
        }
        options[key] = input[i + 1];
    }
    if (!options['--build'] || !options['--batch'] || !['on', 'off'].includes(options['--threads'])) {
        throw new Error('Require --build, --batch and explicit --threads on|off [--scope core|all] [--bits 32|64] [--config NAME]');
    }
    const scope = options['--scope'] || 'all';
    if (!['core', 'all'].includes(scope)) throw new Error('Invalid --scope');
    if (options['--bits'] && !['32', '64'].includes(options['--bits'])) throw new Error('Invalid --bits');
    const output = path.resolve(temporary, options['--batch']);
    const relative = path.relative(temporary, output);
    if (!relative || relative.startsWith('..') || path.isAbsolute(relative) || fs.existsSync(output)) {
        throw new Error('Use a fresh batch strictly below src/temp/LockFreeQueueTest');
    }
    let ancestor = path.dirname(output);
    while (!fs.existsSync(ancestor)) ancestor = path.dirname(ancestor);
    const canonicalAncestor = path.resolve(fs.realpathSync(ancestor));
    if (path.relative(ancestor, canonicalAncestor) !== '') {
        throw new Error('Output ancestor resolves through a link');
    }
    fs.mkdirSync(output, {recursive: true});
    const build = path.resolve(options['--build']);
    const ids = options['--threads'] === 'on' ? core : single;
    const cases = [];
    cases.push({name: 'headers', binary: 'LockFreeQueueIntegration.js', args: ['23'], ids: [23], seconds: 180});
    if (options['--threads'] === 'on') {
        cases.push({name: 'notification', binary: 'LockFreeQueueIntegration.js', args: ['9'], ids: [9], seconds: 180});
    }
    cases.push({name: 'core', binary: 'LockFreeQueueTest.js', args: ['all'], ids, seconds: 180});
    if (scope === 'all') cases.push({name: 'backlog', binary: 'LockFreeQueueMeasurements.js', args: ['22'], seconds: 180});
    if (scope === 'all' && options['--threads'] === 'on') {
        cases.push({name: 'pools', binary: 'LockFreeQueuePerformance.js', args: ['38', '--no-allocation-count'], seconds: 180});
        cases.push({name: 'wave', binary: 'LockFreeQueuePerformance.js', args: ['40', '--no-allocation-count'], seconds: 240});
    }
    const omitted = ['5', '5 --preallocated', '33', '35', '46'];
    if (scope === 'core') omitted.push('22');
    if (scope === 'core' || options['--threads'] !== 'on') omitted.push('38', '40');
    console.log('NOT_RUN performance=' + omitted.join(','));
    const results = [];
    const hashes = {};
    for (const entry of fs.readdirSync(build)) {
        if (/\.(js|wasm)$/.test(entry)) {
            hashes[entry] = crypto.createHash('sha256').update(fs.readFileSync(path.join(build, entry))).digest('hex');
        }
    }
    fs.writeFileSync(path.join(output, 'environment.json'), JSON.stringify({node: process.version,
        omittedPerformance: omitted, platform: process.platform, architecture: process.arch, threads: options['--threads'], hashes,
        scope: 'Node Wasm tests only; not WeChat/device or whole-system acceptance'}, null, 2));
    let referenceTarget;
    for (const test of cases) {
        const command = [path.join(build, test.binary), ...test.args];
        const began = process.hrtime.bigint();
        const result = childProcess.spawnSync(process.execPath, command, {
            cwd: build, env: {...process.env, LFQ_BENCH_PROFILE: 'fixed'}, timeout: test.seconds * 1000, maxBuffer: 32 * 1024 * 1024,
            windowsHide: true
        });
        const raw = Buffer.concat([result.stdout || Buffer.alloc(0), result.stderr || Buffer.alloc(0)]);
        fs.writeFileSync(path.join(output, test.name + '.raw.log'), raw);
        const text = raw.toString('utf8');
        let valid = result.status === 0 && !result.error && controlLines(text, test.name) && !/\bvalid=0\b/.test(text);
        const progress = test.name === 'core' ? progressStages(text) : null;
        if (progress && !progress.valid) valid = false;
        const targets = [...text.matchAll(/^TARGET pointer_bytes=([48]) config=(\S+) threads=([01])\r?$/gm)];
        let target = null;
        if (targets.length !== 1) valid = false;
        else {
            const [, bytes, config, threads] = targets[0];
            const bits = Number(bytes) * 8;
            target = {bits, config, threads};
            if (!referenceTarget) referenceTarget = target;
            valid = valid && referenceTarget.bits === bits && referenceTarget.config === config &&
                (!options['--bits'] || bits === Number(options['--bits'])) &&
                (!options['--config'] || options['--config'] === config) &&
                threads === (options['--threads'] === 'on' ? '1' : '0');
        }
        if (test.name === 'core') {
            const expectedThreads = options['--threads'] === 'on' ? '1' : '0';
            const markers = [...text.matchAll(/^WASM_THREADS enabled=([01])\r?$/gm)];
            const summaries = [...text.matchAll(/^SUMMARY executed=(\d+) failed=(\d+)\r?$/gm)];
            valid = valid && markers.length === 1 && markers[0][1] === expectedThreads &&
                summaries.length === 1 && Number(summaries[0][1]) === test.ids.length && Number(summaries[0][2]) === 0;
        }
        if (test.name === 'notification') valid = valid && notificationEvidence(text);
        if (test.name === 'core') valid = valid && steadyWindows(text, test.ids);
        if (test.ids) {
            const passed = [...text.matchAll(/^PASS id=(\d+)(?=\s|$)/gm)].map(match => Number(match[1])).sort((a, b) => a - b);
            valid = valid && (text.match(/^PASS\b/gm) || []).length === test.ids.length &&
                JSON.stringify(passed) === JSON.stringify(test.ids);
        } else {
            const expectedId = test.name === 'backlog' ? 22 : (test.name === 'pools' ? 38 : 40);
            valid = valid && (text.match(/^PASS\b/gm) || []).length === 1 &&
                new RegExp('^PASS id=' + expectedId + '(?=\\s|$)', 'm').test(text);
            valid = valid && measuredScenarios(test.name, text);
        }
        results.push({name: test.name, target, command, exit: result.status, error: result.error && result.error.message,
            pid: result.pid, signal: result.signal, progress44: progress,
            seconds: Number(process.hrtime.bigint() - began) / 1e9, valid,
            sha256: crypto.createHash('sha256').update(raw).digest('hex')});
        fs.writeFileSync(path.join(output, 'results.json'), JSON.stringify(results, null, 2));
        console.log((valid ? 'PASS ' : 'FAIL ') + test.name);
        if (!valid) console.error('Wasm workload failed; retained log: ' + path.join(output, test.name + '.raw.log'));
    }
    if (results.some(result => !result.valid)) throw new Error('One or more Wasm workloads failed');
}

try { main(); } catch (error) { console.error('HARNESS_FAIL', error.message); process.exitCode = 1; }