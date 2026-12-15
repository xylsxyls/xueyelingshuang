'use strict';

// Node host only. Queue operations, FIFO oracles and timed loops stay inside C++/Wasm.
const fs = require('fs');
const path = require('path');
const crypto = require('crypto');
const childProcess = require('child_process');
const root = path.resolve(__dirname, '../../..');
const temporary = path.join(root, 'src/temp/LockFreeQueueTest');
/** 从同目录的 C++ 登记表一次性读取编号、适用性和中文说明，缺行或顺序冲突直接拒绝。
 * @param {string} source 测试环境头文件全文
 * @returns {Map<number, object>} 以用例编号索引的本批只读登记信息
 */
function caseCatalog(source) {
    const definitions = new Map();
    for (const [, symbol, number] of source.matchAll(/^\s*(LockFreeQueueTest\w+)\s*=\s*(\d+),?\s*$/gm)) {
        if (definitions.has(symbol)) throw new Error('Duplicate case ID definition: ' + symbol);
        definitions.set(symbol, Number(number));
    }
    const table = source.match(/g_lockFreeQueueCases\[\]\s*=\s*\{([\s\S]*?)\};/);
    if (!table) throw new Error('Missing C++ case registry');
    const records = new Map();
    for (const text of table[1].split(/\r?\n/)) {
        if (!text.trim() || text.trim().startsWith('//')) continue;
        const row = text.match(/^\s*\{(LockFreeQueueTest\w+),\s*("[^"]+"),\s*("[^"]+"),\s*("[^"]+"),\s*(true|false),\s*(true|false),\s*(true|false)\},?\s*$/);
        const id = row && definitions.get(row[1]);
        if (id !== records.size + 1) throw new Error('Malformed or unordered registry row: ' + text);
        records.set(id, {id, name: JSON.parse(row[2]), scenario: JSON.parse(row[3]), expected: JSON.parse(row[4]),
            core: row[5] === 'true', pressure: row[6] === 'true', single: row[7] === 'true'});
    }
    if (records.size !== definitions.size || !records.has(50)) throw new Error('Incomplete C++ case registry');
    return records;
}

const registrySource = fs.readFileSync(path.join(__dirname, 'LockFreeQueueTestEnvironment.h'), 'utf8');
const registry = caseCatalog(registrySource);
const core = [...registry.keys()].filter(id => registry.get(id).core);
const single = core.filter(id => registry.get(id).single);
const pressure = new Set([...registry.keys()].filter(id => registry.get(id).pressure));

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

// 只有性能模块可以输出测量记录。核心和集成仍允许各自的诊断信息。
const measurementTags = new Set(['BENCH', 'POLICY_POOL', 'BACKLOG', 'LATENCY', 'POLICY', 'WAVE',
    'POLICY_RESULT', 'WAVE_RESULT', 'MAINTENANCE', 'WAVE_STAGE']);
const otherSuiteTags = new Set(['EXTRA', 'BURST', 'BURST_BEGIN', 'REGISTERED_MPSC', 'REGISTERED_PRODUCERS',
    'PRODUCERS_ONLY', 'RESULT', 'SCHEDULE', 'PREPARED', 'POOL_VERIFY', 'SHRINK', 'OBSERVER', 'SETUP',
    'LANE', 'PREALLOC_VERIFY', 'SCENARIO', 'REGISTRATION', 'REJECTION', 'POOL_PATHS', 'POOL', '[BENCH]']);

/** Reject malformed or duplicate protocol lines before matching case-specific evidence.
 * @param {string} text Complete stdout/stderr transcript of one child
 * @param {string} name Case group selected for this child
 * @param {number} [seconds] 进程总秒数，仅单独检查合成记录时可省略
 * @returns {boolean} Whether control lines match the exact C++ protocol
 */
function controlLines(text, name, seconds = Infinity) {
    const counts = {TARGET: 0, WASM_THREADS: 0, SUMMARY: 0, NOTIFICATION: 0};
    const pass = name === 'core' ? /^PASS id=[1-9]\d* elapsed_ns=\d+$/ :
        (name === 'headers' || name === 'notification' ? /^PASS id=[1-9]\d* scope=queue_snapshot_adapter_only$/ :
            /^PASS id=[1-9]\d*$/);
    const count = {2: 10000, 4: 20000, 19: 2000, 26: 5000, 45: 2000};
    const lanes = {2: [4], 4: [1, 2, 4, 8], 19: [8], 26: [16],
        45: /^WASM_THREADS enabled=1\r?$/m.test(text) ? [4, 4] : []};
    let passed = false, started = '', progress = 0, nestedNs = 0, pendingReturn = '';
    let totalNs = 0;
    for (const line of text.split(/\r?\n/)) {
        const tag = line.match(/^\s*(TARGET|WASM_THREADS|SUMMARY|NOTIFICATION|BEGIN|MPSC|PASS|FAIL|CHECK_FAIL|HARNESS_FAIL|EXCEPTION|MPSC_INCOMPLETE|CANCELLED)\b/);
        const first = line.trim().split(/\s+/, 1)[0];
        if ((name === 'core' || name === 'headers' || name === 'notification') &&
            (otherSuiteTags.has(first) || measurementTags.has(first) || first === 'RESOURCE' ||
            (first === 'ENV' && line.includes('allocation_tracking=')) ||
            (name !== 'core' && (first === 'STEADY' || first === 'STEADY_SAMPLE')))) return false;
        if (passed && name !== 'core' && line.trim()) return false;
        if (/^\s*case\b/.test(line)) {
            if (!pendingReturn || line !== 'case ' + pendingReturn + ' returned 0') return false;
            pendingReturn = '';
            continue;
        }
        if (!tag) continue;
        if (pendingReturn) return false;
        if (['FAIL', 'CHECK_FAIL', 'HARNESS_FAIL', 'EXCEPTION', 'MPSC_INCOMPLETE', 'CANCELLED'].includes(tag[1])) return false;
        if (name === 'core' && counts.SUMMARY) return false;
        if (tag[1] === 'BEGIN') {
            const match = /^BEGIN id=([1-9]\d*) name=/.exec(line);
            if (name !== 'core' || started || !match || /\s(?:id|name)=/.test(line.slice(match[0].length))) return false;
            started = match[1];
            progress = 0;
            nestedNs = 0;
        } else if (tag[1] === 'MPSC') {
            const p = (lanes[started] || [])[progress++];
            const fields = recordFields(line.split(' ').slice(1));
            if (!p || !fields || fields.producers !== String(p) || fields.per_producer !== String(count[started]) ||
                fields.received !== String(p * count[started]) || fields.in_time !== '1' || fields.drained !== '1' ||
                fields.order_valid !== '1' || !unsigned(fields.elapsed_ns) || !unsigned(fields.since_pop_ns) ||
                Number(fields.since_pop_ns) > Number(fields.elapsed_ns) || fields.elapsed_ns >= 30e9 ||
                !unsigned(fields.peak_capacity) || Number(fields.peak_capacity) < 64 ||
                !unsigned(fields.allocations) || Number(fields.allocations) < 2 ||
                !unsigned(fields.rejected_retries) || !unsigned(fields.cas_retries) ||
                (started !== '2' && fields.peak_capacity > 256)) return false;
            nestedNs += Number(fields.elapsed_ns);
        } else if (tag[1] === 'PASS') {
            if (progress !== (lanes[started] || []).length) return false;
            if (!pass.test(line) || (name === 'core' && (!started || !line.startsWith('PASS id=' + started + ' ')))) return false;
            if (name === 'core') {
                pendingReturn = started;
                const elapsed = line.split('elapsed_ns=')[1];
                if (!unsigned(elapsed) || Number(elapsed) < nestedNs) return false;
                totalNs += Number(elapsed);
                if (totalNs > seconds * 1e9 + 1000) return false;
            }
            started = '';
            passed = true;
        } else {
            ++counts[tag[1]];
        }
    }
    const expected = name === 'core' ? 1 : 0;
    return passed && !started && !pendingReturn && counts.TARGET === 1 && counts.WASM_THREADS === expected && counts.SUMMARY === expected &&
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
    let id = 0, windows = 0, ns = 0, samples = 0, sampleNs = -1, lastEmptyNs = -1, received = 0, allocations = 2, retained = 0;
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
            !unsigned(f.retained_bytes) || !Number(f.retained_bytes) || Number(f.retained_bytes) < retained || !unsigned(f.received) ||
            Number(f.received) < received || f.resource_probe !== 'unavailable') return false;
        if (tag === 'STEADY_SAMPLE') {
            if (f.index !== String(samples++) || !unsigned(f.elapsed_ns) || f.elapsed_ns >= 11e9 ||
                (sampleNs < 0 ? f.elapsed_ns >= 10e9 : f.elapsed_ns < sampleNs + 10e9) ||
                f.capacity !== String(capacity)) return false;
            allocations = Number(f.allocations);
            retained = Number(f.retained_bytes);
            sampleNs = Number(f.elapsed_ns);
            received = Number(f.received);
            if (!received) lastEmptyNs = sampleNs;
            continue;
        }
        const bound = (id === 18 || id === 37) ? windows : Number(id === 36);
        if (!unsigned(f.cas_retries) || !unsigned(f.retry_refusals) ||
            tag !== 'STEADY' || sampleNs < 0 || f.observations !== String(samples) ||
            f.active_ns >= sampleNs + 10e9 || f.seconds !== '1' || !unsigned(f.active_ns) ||
            !unsigned(f.last_first_ns) || f.last_first_ns >= 1e9 || lastEmptyNs > f.last_first_ns ||
            f.active_ns < 1e9 || f.active_ns >= 11e9 || f.received < 8 || f.producer_context !== String(bound) ||
            f.positive_threshold !== String(Number(id === 18)) || f.prefix_pool !== String(Number(large)) ||
            !unsigned(f.prefix_calls) || (prefix ? f.prefix_calls * 64 < f.received : Number(f.prefix_calls) !== 0) ||
            f.used_nodes !== '1' || f.free_nodes !== String(capacity - 1) || f.retired_nodes !== '0' ||
            f.active_producers !== '0' || f.producer_failed !== '0' || f.data_and_resource_valid !== '1') return false;
        ns += Math.max(Number(f.active_ns), sampleNs);
        allocations = 2;
        retained = 0;
        ++windows;
        samples = 0;
        sampleNs = lastEmptyNs = -1;
        received = 0;
    }
    return !id && !pending.size;
}

/** 同时检查通知数量、有限等待实耗和超时未消耗许可。
 * @param {string} text 通知集成程序输出
 * @param {number} [seconds] 进程总秒数，仅单独检查合成记录时可省略
 * @returns {boolean} 通知记录是否唯一有效
 */
function notificationEvidence(text, seconds = Infinity) {
    const rows = text.match(/^NOTIFICATION\b.*$/gm) || [];
    if (rows.length !== 1) return false;
    const match = rows[0].trimEnd().match(/^NOTIFICATION received=6000 wake_permits=191 coalesced_batch=32 finite_wait_ms=5 waited_ns=(\d+) committed=0 valid=1$/);
    return !!match && unsigned(match[1]) && Number(match[1]) >= 4000000 && Number(match[1]) <= seconds * 1e9 + 1000;
}

/** Check that each requested Wasm benchmark scenario produced its own evidence.
 * @param {string} suite Backlog, pool, or wave workload name
 * @param {string} log Output from a single invocation of the C++ workload
 * @param {number} [seconds] 进程总秒数，仅单独检查合成记录时可省略
 * @returns {boolean} Whether every expected scenario and phase completed exactly once
 */
function measuredScenarios(suite, log, seconds = Infinity) {
    const pending = new Set();
    const started = new Set();
    const capacities = new Map();
    let minimumNs = 0;
    pending.add(suite === 'backlog' ? 'environment' : 'benchmark');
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
    let step = 0, grows = 0, peak = 0, lastCapacity = 0, clipped = false, pushNs = 0, popNs = 0;
    for (const line of log.split(/\r?\n/)) {
        const [tag, ...tokens] = line.trim().split(/\s+/);
        if (otherSuiteTags.has(tag) || ['MPSC', 'STEADY', 'STEADY_SAMPLE', 'NOTIFICATION'].includes(tag)) return false;
        if (tag === 'ENV' && line.includes('allocation_tracking=')) {
            const config = recordFields(tokens);
            const pointer = log.match(/^TARGET pointer_bytes=(4|8) /m);
            if (!config || !pending.delete('environment') || config.allocation_tracking !== 'disabled' ||
                config.implementation !== 'current' || config.preallocated !== '0' || config.seed !== '20261104' ||
                !unsigned(config.queue_object_bytes) || !Number(config.queue_object_bytes) ||
                !pointer || config.pointer_bytes !== pointer[1]) return false;
            continue;
        }
        if (!measurementTags.has(tag)) continue;
        if (!line.startsWith(tag + ' ')) return false;
        const fields = recordFields(tokens);
        if (!fields) return false;
        // 场景字段仅由声明行或明确报告阶段的记录提供，禁止覆盖当前分组。
        if (('case' in fields) !== (tag === 'POLICY' || tag === 'WAVE') ||
            ('cycle' in fields) !== (tag === 'POLICY' || tag === 'WAVE_STAGE') ||
            ('phase' in fields) !== ['POLICY', 'WAVE_STAGE', 'MAINTENANCE'].includes(tag) ||
            ('operation' in fields) !== (tag === 'LATENCY')) return false;
        // Configuration rows declare items. Only the two result tags report operations.
        const operationRow = tag === 'POLICY_RESULT' || tag === 'WAVE_RESULT';
        if (('operations' in fields) !== operationRow || ('items' in fields) !== (tag === 'POLICY') ||
            ('elapsed_ns' in fields) !== (operationRow || tag === 'MAINTENANCE')) return false;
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
            // 与 C++ 的分位序号一致。分组中每一项至少等于该组起点读数。
            const last = Number(fields.samples) - 1;
            const ranks = [Math.floor(last / 2), Math.floor(last * 95 / 100), Math.floor(last * 99 / 100), last];
            if (last >= 4000000 || ranks.some((rank, i) => i && rank === ranks[i - 1] &&
                fields[percentiles[i]] !== fields[percentiles[i - 1]])) return false;
            const minimum = ranks.reduce((total, rank, i) =>
                total + Number(fields[percentiles[i]]) * (i === 3 ? 1 : ranks[i + 1] - rank), 0);
            const lanes = fields.operation === 'pop' ? 1 : Number(id.match(/_p(\d+)(?:\/|$)/)?.[1] ?? 1);
            if (suite === 'backlog') minimumNs += minimum;
            if (suite !== 'backlog' && (!['push', 'pop', 'push_including_retry'].includes(fields.operation) ||
                Math.max(Number(fields.max_ns), minimum / lanes) > (fields.operation === 'pop' ? popNs : pushNs) ||
                !pending.delete(`${id}/${fields.operation}/${fields.samples}`))) return false;
        } else if (tag === 'POLICY') {
            id = `${fields.case}/${fields.phase}/${fields.cycle}`;
            pushNs = popNs = 0;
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
            pushNs = popNs = step = grows = peak = 0;
            lastCapacity = 750;
            clipped = false;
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
                capacity % 2 || capacity > 1500 || !pending.delete(`${id}/${fields.cycle}/${fields.phase}/${fields.backlog}`)) return false;
            grows = Number(fields.grows);
            lastCapacity = capacity;
            clipped = clipped || (capacity - 750) % 128 !== 0;
            peak = Math.max(peak, capacity);
        } else {
            const key = tag === 'MAINTENANCE' ? fields.phase : 'result/' + fields.operations;
            if (tag === 'MAINTENANCE' && !['reclaim', 'shrink'].includes(key)) return false;
            if (tag !== 'MAINTENANCE' && (fields.allocation_tracking !== 'disabled' ||
                'allocations' in fields || 'allocated_bytes' in fields)) return false;
            if (tag === 'WAVE_RESULT' && (Number(fields.elapsed_ns) >= 60000000000 || fields.timed_pushes !== '1181648' || fields.timed_pops !== '1182148' ||
                step !== 12 || !ticks('peak_capacity') || Number(fields.peak_capacity) < peak ||
                Number(fields.peak_capacity) > 750 + 128 * (grows + Number(id.split('_p')[1])) ||
                Number(fields.peak_capacity) > 1500 || !ticks('explicit_maintenance_calls') || !ticks('explicit_released') ||
                fields.peak_capacity % 2 || fields.explicit_released % 2 ||
                (fields.peak_capacity < 1500 && (clipped || (fields.peak_capacity - 750) % 128 || fields.explicit_released % 128)) ||
                Number(fields.explicit_released) + (lastCapacity - 750) > grows * 128 ||
                !ticks('explicit_maintenance_ns') || Number(fields.explicit_maintenance_ns) > Number(fields.elapsed_ns) ||
                Number(fields.explicit_maintenance_calls) * 1000000 > Number(fields.elapsed_ns) ||
                (Number(fields.explicit_maintenance_calls) > 0 && Number(fields.explicit_maintenance_ns) > Number(fields.elapsed_ns) - 1000000) ||
                (Number(fields.explicit_maintenance_calls) === 0 && (Number(fields.explicit_released) !== 0 ||
                    Number(fields.explicit_maintenance_ns) !== 0)))) return false;
            const paired = tag === 'POLICY_RESULT' && id.startsWith('bounded');
            if ((tag === 'WAVE_RESULT' || paired) &&
                (fields.retry_metrics_available !== '0' || 'rejected_retries' in fields || 'capacity_rejections' in fields)) return false;
            if (!paired && ['producer_elapsed_ns', 'consumer_elapsed_ns', 'first_pop_ns'].some(key => key in fields)) return false;
            if (!paired && tag !== 'WAVE_RESULT' &&
                ['rejected_retries', 'capacity_rejections', 'retry_metrics_available'].some(key => key in fields)) return false;
            if (tag === 'POLICY_RESULT' && (!ticks('grow_delta') || Number(fields.grow_delta) !== requiredGrowth ||
                (paired && (Number(fields.elapsed_ns) >= 30000000000 ||
                    !ticks('producer_elapsed_ns') || !ticks('consumer_elapsed_ns') || !ticks('first_pop_ns') ||
                    Number(fields.first_pop_ns) >= Number(fields.producer_elapsed_ns) ||
                    Number(fields.first_pop_ns) > Number(fields.consumer_elapsed_ns) || Number(fields.consumer_elapsed_ns) <= 0 ||
                    Math.max(Number(fields.producer_elapsed_ns), Number(fields.consumer_elapsed_ns)) !== Number(fields.elapsed_ns))) ||
                !(Number(fields.items_per_second) > 0) ||
                Math.abs(Number(fields.items_per_second) * Number(fields.elapsed_ns) / (Number(fields.operations) * 1e9) - 1) > 1e-5)) return false;
            if (operationRow) {
                pushNs = Number(fields.producer_elapsed_ns ?? fields.elapsed_ns);
                popNs = Number(fields.consumer_elapsed_ns ?? fields.elapsed_ns);
            }
            if (key === 'shrink') {
                const after = Number(fields.after_capacity);
                if (!ticks('released') || !ticks('before_capacity') || !ticks('after_capacity') || ![64, 512, 576].includes(after) ||
                    Number(fields.before_capacity) !== capacities.get(id) ||
                    Number(fields.released) !== capacities.get(id) - after) return false;
                capacities.set(id, -after);
            }
            if (!ticks('elapsed_ns') || (tag !== 'MAINTENANCE' && Number(fields.elapsed_ns) === 0) ||
                (tag === 'WAVE_RESULT') !== (suite === 'wave') ||
                fields.valid !== '1' || !pending.delete(id + '/' + key)) return false;
            // 38 的独立回收与缩容相加。40 的维护时间已经包含在该场景中。
            minimumNs += Number(fields.elapsed_ns);
        }
    }
    return pending.size === 0 && minimumNs <= seconds * 1e9 + 1000;
}

/** Preserve individual progress when a core process times out or fails validation.
 * @param {string} text Child transcript, possibly incomplete
 * @param {number[]} ids Cases selected for this build
 * @param {boolean} accepted Whether the entire core run was validated
 * @returns {object[]} Per-case evidence, without crediting a broken run
 */
function coreOutcomes(text, ids, accepted) {
    const events = new Map();
    for (const match of text.matchAll(/^(BEGIN|PASS|FAIL) id=(\d+)(?=\s|$)/gm)) {
        events.set(Number(match[2]), match[1]);
    }
    return ids.map(id => {
        const event = events.get(id);
        const status = !event ? 'NOT_RUN' : event !== 'PASS' ? 'FAIL' : accepted ? 'PASS' : 'INVALID_BATCH';
        return {id, status, lastEvent: event || null};
    });
}

/** 即时输出和最终汇总共用同一判定。核心项须有用例事件，不能只凭进程号认定已执行。
 * @param {Object} result 一次模块运行的记录
 * @returns {Object[]} 该进程对应的用例编号和状态
 */
function caseOutcomes(result) {
    return result.coreCases || [{id: Number(result.command[1]),
        status: !result.pid ? 'NOT_RUN' : result.valid ? 'PASS' : 'FAIL'}];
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
    verify(remainingMillis(2000000n, 1999999n) === 1, true, 'Lost last nanosecond');
    verify(remainingMillis(2000000n, 2000000n), false, 'Accepted exact deadline');
    verify(remainingMillis(2000000n, 2100000n), false, 'Accepted delayed close');
    const rows = 'TARGET pointer_bytes=4 config=Release threads=1\n' +
        'ENV allocation_tracking=disabled pointer_bytes=4 queue_object_bytes=512 seed=20261104 implementation=current preallocated=0\n' +
        [1, 1024, 65536, 262144].map(n => `BACKLOG count=${n} first_pop_ns=0 valid=1\n` +
        `LATENCY operation=pop_backlog samples=${n} p50_ns=0 p95_ns=${n === 1 ? 0 : 1}` +
        ` p99_ns=${n === 1 ? 0 : 2} max_ns=${n === 1 ? 0 : 3}`).join('\n');
    for (const tag of ['EXTRA', 'PRODUCERS_ONLY', 'PREALLOC_VERIFY', 'SCENARIO']) {
        verify(measuredScenarios('backlog', rows + '\n' + tag + ' operations=1 valid=1'), false, 'Unexpected workload');
    }
    const args = ['--build', 'modules', '--threads', 'on', '--batch', 'test', '--bits', '32'];
    let accepted = true;
    try { parseOptions([...args.slice(0, 5), '--scope']); } catch (error) { accepted = false; }
    verify(accepted, false, 'Missing batch value accepted');
    const options = parseOptions(args);
    const target32 = {bits: 32, config: 'Release', threads: '1'};
    verify(matchesTarget(options, {...target32, bits: 64}), false, 'Wrong initial target');
    verify(matchesTarget(options, target32), true, 'Matching target rejected');
    verify(matchesTarget(options, {...target32, config: 'Debug'}, target32), false, 'Mixed configs');
    verify(measuredScenarios('backlog', rows), true, 'Valid latency evidence rejected');
    verify(measuredScenarios('backlog', rows.replace(/samples=262144 .*/, 'samples=262144 p50_ns=1000000 ' +
        'p95_ns=1000000 p99_ns=1000000 max_ns=1000000'), 1), false, 'Impossible cumulative backlog latency');
    verify(measuredScenarios('backlog', rows.replace('BACKLOG count=1 ', 'BACKLOG count=1 elapsed_ns=1 ')),
        false, 'Backlog has no throughput window');
    for (const [from, to] of [['allocation_tracking=disabled', 'allocation_tracking=enabled'],
        ['implementation=current', 'implementation=std_list_mutex'], ['preallocated=0', 'preallocated=1'],
        [' first_pop_ns=0', ''], [' max_ns=3', ''], ['samples=1 ', 'samples=2 '],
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
    for (const key of ['producer_elapsed_ns', 'consumer_elapsed_ns', 'first_pop_ns']) {
        verify(measuredScenarios('wave', wave.replace('elapsed_ns=1000001', 'elapsed_ns=1000001 ' + key + '=2000000')),
            false, 'Extra wave timing field: ' + key);
    }
    verify(measuredScenarios('wave', wave.replace('elapsed_ns=1000001', 'elapsed_ns=1000001 producer_elapsed_ns=2000000')
        .replace('max_ns=1', 'max_ns=1000002')), false, 'Latency outside wave window');
    verify(measuredScenarios('wave', wave, 0.009),
        false, 'Wave transfer total exceeds process');
    verify(measuredScenarios('pools', pools, 42.1), true, 'Parallel transfer counted twice');
    verify(measuredScenarios('pools', pools.replace('phase=reclaim elapsed_ns=0', 'phase=reclaim elapsed_ns=181000000000'), 180),
        false, 'Reclaim exceeds process');
    verify(measuredScenarios('pools', pools.replace('phase=shrink elapsed_ns=1', 'phase=shrink elapsed_ns=1000000000'), 42.1),
        false, 'Shrink and transfers exceed process');
    verify(measuredScenarios('backlog', rows.replace('max_ns=3', 'max_ns=2000000'), 0.001), false, 'Backlog exceeds process');
    const invalidValley = wave.replace('phase=1 backlog=500 capacity=1134', 'phase=1 backlog=500 capacity=1006');
    verify(invalidValley === wave || measuredScenarios('wave', invalidValley), false, 'Capacity rebound without growth');
    const reuse = pools.indexOf('allocations=12', pools.indexOf('POLICY case=default_zero phase=reuse'));
    for (const bad of [pools.replace('used=1 free=63 ', 'used=2 free=62 '),
        pools.slice(0, reuse) + pools.slice(reuse).replace('allocations=12', 'allocations=13'),
        pools.replace(snapshot(65536, 10), snapshot(32769, 10)), pools.replace('grow_delta=16', 'grow_delta=2'), pools.replace('grow_delta=10', 'grow_delta=0'),
        pools.replace(snapshot(64, 8), snapshot(64, 8).replace('retained_bytes=65536', 'retained_bytes=2097152')),
        pools.replace(snapshot(64, 8), snapshot(64, 8).replace('allocations=10', 'allocations=11')),
        pools.replace('grow_delta=10', 'grow_delta=10 producer_elapsed_ns=1 consumer_elapsed_ns=1 first_pop_ns=2'),
        pools.replace('grow_delta=10', 'grow_delta=10 retry_metrics_available=0'),
        pools.replace('first_pop_ns=400000000', 'first_pop_ns=900000000'),
        pools.replace('consumer_elapsed_ns=1000000000', 'consumer_elapsed_ns=999999999'),
        pools.replace('used=1 free=255', 'used=2 free=254'),
        pools.replace(snapshot(256, 0), snapshot(256, 0).replace('allocations=2 ', 'allocations=4103 ')),
        pools.replace('grow_delta=0', 'grow_delta=1'), pools.replace('items_per_second=200000 grow_delta=0', 'items_per_second=200000 grow_delta=1'),
        pools.replace('elapsed_ns=1000000000 items_per_second=200000', 'elapsed_ns=30000000000 items_per_second=6666.67')]) {
        verify(bad === pools || measuredScenarios('pools', bad), false, 'Invalid growth or pressure evidence');
    }
    verify(measuredScenarios('pools', pools.replace('after_capacity=64 released=4032', 'after_capacity=65 released=4031')
        .replace('capacity=64 used=1 free=63', 'capacity=65 used=1 free=64')), false, 'Cannot split a shrink block');
    verify(measuredScenarios('pools', pools + ' ' + latency('push', 512)), false, 'Indented latency accepted');
    const target = 'TARGET pointer_bytes=4 config=Release threads=1\n';
    const begin = 'BEGIN id=1 name=basic\n';
    const good = target + 'WASM_THREADS enabled=1\n' + begin + 'PASS id=1 elapsed_ns=12\ncase 1 returned 0\nSUMMARY executed=1 failed=0\n';
    const header = target + 'PASS id=23 scope=queue_snapshot_adapter_only\n';
    verify(controlLines(good, 'core'), true, 'Valid control records');
    for (const row of ['POLICY_RESULT operations=1 valid=1', '  LATENCY operation=pop', 'EXTRA operation=size_one',
        '[BENCH] pop_empty', 'ENV allocation_tracking=disabled', 'RESOURCE phase=drained']) {
        verify(controlLines(good.replace('PASS', row + '\nPASS'), 'core'), false, 'Mixed core records');
        verify(controlLines(header.replace('PASS', row + '\nPASS'), 'headers'), false, 'Mixed header records');
    }
    verify(controlLines(good.replace('elapsed_ns=12', 'elapsed_ns=2000000'), 'core', 0.001), false, 'Core exceeds process');
    const partial = caseOutcomes({pid: 1, valid: false,
        coreCases: coreOutcomes(begin + 'PASS id=1 elapsed_ns=12\nBEGIN id=2 name=mpsc\n', [1, 2, 3], false)});
    verify(partial.map(item => item.status).join(',') === 'INVALID_BATCH,FAIL,NOT_RUN', true, 'Interrupted core report');
    const mpsc = good.replace('case 1 returned', 'case 2 returned').replace(/id=1/g, 'id=2').replace('elapsed_ns=12', 'elapsed_ns=11000000').replace('PASS id=2', 'MPSC producers=4 per_producer=10000 received=40000 ' +
        'peak_capacity=64 allocations=2 rejected_retries=0 cas_retries=0 in_time=1 drained=1 order_valid=1 since_pop_ns=100 elapsed_ns=10000000\nPASS id=2');
    verify(controlLines(mpsc, 'core'), true, 'Valid MPSC evidence');
    for (const bad of [mpsc.replace(/^MPSC .*\n/m, ''), mpsc.replace('received=40000', 'received=2'),
        mpsc.replace('elapsed_ns=11000000', 'elapsed_ns=9999999'), mpsc.replace('allocations=2 ', ''),
        mpsc.replace('allocations=2 ', 'allocations=1 '), mpsc.replace('peak_capacity=64', 'peak_capacity=63'), mpsc.replace('cas_retries=0 ', ''),
        'MPSC_INCOMPLETE lane=2\n' + mpsc, 'CANCELLED id=2 drained=1\n' + mpsc,
        mpsc.replace('elapsed_ns=10000000', 'elapsed_ns=30000000000'), mpsc.replace('order_valid=1', 'order_valid=0')]) {
        verify(controlLines(bad, 'core'), false, 'Wrong MPSC progress');
    }
    verify(controlLines(header, 'headers'), true, 'Valid header records');
    verify(controlLines(target + 'PASS id=38\nPOLICY case=late\n', 'pools'), false, 'Benchmark PASS must be last');
    for (const bad of [good.replace('case 1 returned 0', 'case 1 returned 1'), good.replace('case 1 returned 0', ''),
        good.replace('case 1 returned 0', 'case 1 returned 0\ncase 1 returned 0'), good.replace(begin, ''), good.replace(begin, begin + begin), good.replace('PASS id=1', 'PASS id=2'),
        good + begin, good.replace('id=1', 'id=1 id=2'), good.replace('name=basic', 'name=basic id=2'), good + 'SUMMARY executed=0 failed=1 extra=x\n',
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
            'STEADY observations=1 retry_refusals=0 cas_retries=0 producer_context=0 seconds=1 active_ns=1000000000 last_first_ns=999999999 positive_threshold=0 prefix_pool=' + i +
            ' prefix_calls=' + (i * 2) + ' used_nodes=1 free_nodes=' + (i ? 8191 : 255) +
            ' retired_nodes=0 active_producers=0 producer_failed=0 data_and_resource_valid=1' + resources + '\n';
    }).join('') + 'PASS id=25 elapsed_ns=2000000000\n';
    verify(steadyWindows(steady, [25]), true, 'Valid steady windows rejected');
    for (const bad of [steady.replace(/^STEADY .*\n/m, ''), steady.replace(/^STEADY_SAMPLE.*\n/m, ''),
        steady.replace('prefix_pool=1', 'prefix_pool=0'), steady.replace('prefix_calls=2', 'prefix_calls=1'),
        steady.replace('active_ns=1000000000', 'active_ns=1'), steady.replace('elapsed_ns=2000000000', 'elapsed_ns=1'),
        steady.replace('elapsed_ns=0', 'elapsed_ns=1000000000').replace('received=80', 'received=0'),
        steady.replace('last_first_ns=999999999 ', ''), steady.replace('last_first_ns=999999999', 'last_first_ns=1000000000'),
        steady.replace('last_first_ns=999999999', 'last_first_ns=1000000001'),
        steady.replace('observations=1', 'observations=2'), steady.replace('index=0', 'index=1'),
        steady.replace('retained_bytes=8192', 'retained_bytes=8193'), steady.replace('cas_retries=0 ', ''),
        steady.replace('retry_refusals=0 ', ''), steady.replace('allocations=2', 'allocations=3'), steady.replace('elapsed_ns=0', 'elapsed_ns=10999000000'),
        steady.replace('producer_context=0', 'producer_context=1'), steady + steady]) {
        verify(steadyWindows(bad, [25]), false, 'Invalid steady windows accepted');
    }
    const wake = 'NOTIFICATION received=6000 wake_permits=191 coalesced_batch=32 finite_wait_ms=5 waited_ns=5000000 committed=0 valid=1';
    verify(controlLines(target + 'PASS id=9 scope=queue_snapshot_adapter_only\n' + wake, 'notification'), false,
        'Notification after completion accepted');
    verify(measuredScenarios('wave', wave.replace(/1134/g, '1132')), false, 'Partial block below limit accepted');
    verify(measuredScenarios('pools', pools.replace('phase=reclaim', 'phase=reclaim cycle=99')), false, 'Wrong maintenance cycle');
    verify(measuredScenarios('pools', pools.replace(/(operation=push_including_retry .*?)max_ns=1/, '$1max_ns=900000001')),
        false, 'Latency longer than the producer window');
    verify(measuredScenarios('wave', wave.replace('max_ns=1', 'max_ns=1000002')), false, 'Latency longer than the wave');
    verify(measuredScenarios('wave', wave.replace('peak_capacity=1134', 'peak_capacity=1500')), false, 'Impossible reservation peak');
    verify(measuredScenarios('wave', wave.replace('peak_capacity=1134', 'peak_capacity=1135')), false,
        'Odd wave capacity accepted');
    verify(notificationEvidence(wake), true, 'Valid notification rejected');
    verify(notificationEvidence(wake, 0.002), false, 'Notification wait exceeds process');
    for (const bad of [wake.replace('5000000', '1'), wake.replace('committed=0', 'committed=1'), wake + '\n' + wake]) {
        verify(notificationEvidence(bad), false, 'Invalid finite wait accepted');
    }
    verify(measuredScenarios('wave', wave.replace('explicit_released=0', 'explicit_released=1')), false, 'Impossible cumulative release accepted');
    console.log(`PASS Wasm evidence checks: ${valid} valid, ${invalid} invalid fixtures`);
}

/** 在创建批次前检查所有参数和值
 * @param {string[]} input 不含 Node 和脚本路径的参数
 * @returns {Object} 经校验的执行选项
 */
function parseOptions(input) {
    const options = {};
    for (let i = 0; i < input.length; i += 2) {
        const key = input[i];
        if (!['--build', '--batch', '--threads', '--scope', '--bits', '--config'].includes(key) || options[key] !== undefined ||
            !input[i + 1]?.trim() || input[i + 1].startsWith('--')) {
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
    return options;
}

/** 核对指定目标和同批次身份。显式请求不匹配时不建立默认值。
 * @param {Object} options 运行参数
 * @param {Object} target 当前模块的目标信息
 * @param {Object|undefined} reference 同批次首个身份有效的目标
 * @returns {boolean} 位宽、配置和线程模式是否一致
 */
function matchesTarget(options, target, reference) {
    return target.threads === (options['--threads'] === 'on' ? '1' : '0') &&
        (!options['--bits'] || target.bits === Number(options['--bits'])) &&
        (!options['--config'] || target.config === options['--config']) &&
        (!reference || (reference.bits === target.bits && reference.config === target.config));
}

/** 把剩余预算向上取整到毫秒，精确到达截止点即视为超时。
 * @param {bigint} deadline 单调时钟的截止时刻，单位纳秒
 * @param {bigint} now 当前单调时刻，单位纳秒
 * @returns {number} 定时器剩余毫秒，0 表示已超时
 */
function remainingMillis(deadline, now) {
    return now >= deadline ? 0 : Math.ceil(Number(deadline - now) / 1e6);
}

/** 将子进程已经送达的进度直接写到本次用例的文件。单路最多保留 32 MiB。
 * @param {string[]} command Node 参数，首项为当前快照内的脚本
 * @param {number} seconds 本次用例的截止时间，单位秒
 * @param {string} log 输出文件前缀
 * @returns {Promise<Object>} 两路输出关闭后的进程状态，含超时和收集错误
 */
function runChild(command, seconds, log) {
    return new Promise(resolve => {
        const start = process.hrtime.bigint();
        const deadline = start + BigInt(seconds) * 1000000000n;
        const child = childProcess.spawn(process.execPath, command, {
            cwd: path.dirname(command[0]), env: {...process.env, LFQ_BENCH_PROFILE: 'fixed'},
            stdio: ['ignore', 'pipe', 'pipe'], windowsHide: true
        });
        let failure;
        const stop = error => {
            if (failure) return;
            failure = error;
            if (child.pid && child.exitCode === null && child.signalCode === null) child.kill('SIGKILL');
        };
        // 创建进程计入预算。定时器可能提早触发，也可能晚于 close 事件。
        let timer;
        const checkDeadline = () => {
            const delay = remainingMillis(deadline, process.hrtime.bigint());
            if (delay) timer = setTimeout(checkDeadline, delay);
            else stop(new Error('Case timed out'));
        };
        child.on('error', stop);
        for (const [stream, suffix] of [[child.stdout, '.raw.log'], [child.stderr, '.stderr.log']]) {
            if (!stream) continue;
            let bytes = 0;
            stream.on('error', stop);
            stream.on('data', chunk => {
                if (failure) return;
                const size = Math.min(chunk.length, 32 * 1024 * 1024 - bytes);
                try {
                    if (size) fs.appendFileSync(log + suffix, chunk.subarray(0, size), {flag: bytes ? 'a' : 'wx'});
                    bytes += size;
                    if (size < chunk.length) stop(new Error('Output limit exceeded: ' + suffix));
                } catch (error) { stop(error); }
            });
        }
        child.once('close', (status, signal) => {
            const end = process.hrtime.bigint();
            clearTimeout(timer);
            if (!failure && !remainingMillis(deadline, end)) failure = new Error('Case timed out');
            resolve({status, signal, pid: child.pid, error: failure, seconds: Number(end - start) / 1e9});
        });
        checkDeadline();
    });
}

/** Run isolated Wasm cases, validate their evidence, and retain logs on failure
 * @returns {Promise<void>} Rejects on invalid arguments, execution, or result evidence
 */
async function main() {
    const input = process.argv.slice(2);
    if (input.length === 1 && input[0] === '--self-test') return selfTest();
    if (input.length === 1 && input[0] === '--help') {
        console.log('node run_wasm.js --build NATIVE_OR_PTHREAD_WASM_BUILD --batch UNIQUE_NAME --threads on|off [--scope core|all] [--bits 32|64] [--config NAME]');
        return;
    }
    const options = parseOptions(input);
    const scope = options['--scope'] || 'all';
    const output = path.resolve(temporary, options['--batch']);
    const relative = path.relative(temporary, output);
    if (!relative || relative.startsWith('..') || path.isAbsolute(relative)) {
        throw new Error('Use a fresh batch strictly below src/temp/LockFreeQueueTest');
    }
    let ancestor = path.dirname(output);
    while (!fs.existsSync(ancestor)) ancestor = path.dirname(ancestor);
    const canonicalAncestor = path.resolve(fs.realpathSync(ancestor));
    if (path.relative(ancestor, canonicalAncestor) !== '') {
        throw new Error('Output ancestor resolves through a link');
    }
    // 祖先目录允许共用，末级批次只能由一个进程创建，防止同名批次覆盖证据。
    fs.mkdirSync(path.dirname(output), {recursive: true});
    fs.mkdirSync(output);
    const source = path.resolve(options['--build']);
    const build = path.join(output, 'modules');
    const ids = options['--threads'] === 'on' ? core : single;
    const cases = [];
    cases.push({name: 'headers', binary: 'LockFreeQueueIntegration.js', args: ['23'], ids: [23], seconds: 180});
    if (options['--threads'] === 'on') {
        cases.push({name: 'notification', binary: 'LockFreeQueueIntegration.js', args: ['9'], ids: [9], seconds: 180});
    }
    // 每项一个进程，前项失败或超时不影响后续进程的独立判定。
    for (const id of ids) {
        cases.push({name: 'core', binary: 'LockFreeQueueTest.js', args: [String(id)], ids: [id], seconds: 180});
    }
    if (scope === 'all') cases.push({name: 'backlog', binary: 'LockFreeQueueMeasurements.js', args: ['22'], seconds: 180});
    if (scope === 'all' && options['--threads'] === 'on') {
        cases.push({name: 'pools', binary: 'LockFreeQueuePerformance.js', args: ['38', '--no-allocation-count'], seconds: 180});
        cases.push({name: 'wave', binary: 'LockFreeQueuePerformance.js', args: ['40', '--no-allocation-count'], seconds: 240});
    }
    // 执行顺序和分类统计使用同一张压力用例表。集成项和计时项也按组内编号排序。
    const order = test => Number(test.args[0]) + (pressure.has(Number(test.args[0])) ? 100 : 0);
    cases.sort((left, right) => order(left) - order(right));
    const omitted = ['5', '5 --preallocated', '33', '35', '46'];
    if (scope === 'core') omitted.push('22');
    if (scope === 'core' || options['--threads'] !== 'on') omitted.push('38', '40');
    console.log('NOT_RUN performance=' + omitted.join(','));
    const results = [];
    // 在本批目录执行同一份快照，避免后续构建替换尚未启动的模块。
    fs.mkdirSync(build);
    const hashes = {};
    for (const entry of fs.readdirSync(source)) {
        if (!/\.(js|wasm)$/.test(entry) || !fs.statSync(path.join(source, entry)).isFile()) continue;
        const bytes = fs.readFileSync(path.join(source, entry));
        hashes[entry] = crypto.createHash('sha256').update(bytes).digest('hex');
        fs.writeFileSync(path.join(build, entry), bytes, {flag: 'wx'});
    }
    for (const [entry, hash] of Object.entries(hashes)) {
        if (crypto.createHash('sha256').update(fs.readFileSync(path.join(source, entry))).digest('hex') !== hash) {
            throw new Error('Wasm input changed during snapshot: ' + entry);
        }
    }
    fs.writeFileSync(path.join(output, 'environment.json'), JSON.stringify({node: process.version,
        requestedBits: options['--bits'] || null, requestedConfig: options['--config'] || null, selection: scope,
        omittedFunctional: options['--threads'] === 'off' ? [9, ...core.filter(id => !single.includes(id))].sort((a, b) => a - b) : [],
        registrySha256: crypto.createHash('sha256').update(registrySource).digest('hex'),
        selectedCases: cases.map(test => registry.get(Number(test.args[0]))),
        omittedPerformance: omitted, platform: process.platform, architecture: process.arch, threads: options['--threads'], hashes,
        scope: 'Node Wasm tests only; not WeChat/device or whole-system acceptance'}, null, 2));
    // 先写临时文件再替换，避免中断时破坏上一条已完成记录。
    const save = (name, data) => {
        const dest = path.join(output, name);
        fs.writeFileSync(dest + '.tmp', JSON.stringify(data, null, 2));
        fs.renameSync(dest + '.tmp', dest);
    };
    const batchStart = process.hrtime.bigint();
    let referenceTarget;
    const mismatched = new Map();
    const cancellation = path.join(output, 'cancel.request');
    for (const test of cases) {
        // 只在用例之间响应停止请求，正在执行的进程仍需给出完整结果。
        if (fs.existsSync(cancellation)) break;
        const command = [path.join(build, test.binary), ...test.args];
        const label = test.name === 'core' ? 'core-' + test.ids[0] : test.name;
        save('current.json', {label, command, completed: results.length, planned: cases.length});
        // Node 能启动也不代表入口存在。缺少所选模块时只跳过该程序，保留其他独立任务。
        const missing = [test.binary, test.binary.replace(/\.js$/, '.wasm')].filter(file => !hashes[file]);
        const unavailable = mismatched.get(test.binary) ||
            (missing.length ? 'Missing module: ' + missing.join(', ') : '');
        const result = unavailable ? {status: null, error: new Error(unavailable)} :
            await runChild(command, test.seconds, path.join(output, label));
        const stdout = path.join(output, label + '.raw.log');
        const stderr = path.join(output, label + '.stderr.log');
        if (!fs.existsSync(stdout)) fs.writeFileSync(stdout, '', {flag: 'wx'});
        const raw = fs.readFileSync(stdout);
        const errors = fs.existsSync(stderr) ? fs.readFileSync(stderr) : Buffer.alloc(0);
        const text = raw.toString('utf8');
        const diagnostic = errors.toString('utf8');
        let valid = result.status === 0 && !result.error && controlLines(text, test.name, result.seconds) &&
            !/\bvalid=0\b/.test(text) && !/^\s*(?:FAIL|CHECK_FAIL|EXCEPTION|HARNESS_FAIL|MPSC_INCOMPLETE|CANCELLED)\b|\bvalid=0\b/m.test(diagnostic);
        const progress = test.name === 'core' && test.ids[0] === 44 ? progressStages(text) : null;
        if (!progress && /^\s*PROGRESS_STAGE\b/m.test(text)) valid = false;
        if (progress && !progress.valid) valid = false;
        const targets = [...text.matchAll(/^TARGET pointer_bytes=([48]) config=(\S+) threads=([01])\r?$/gm)];
        let target = null;
        if (targets.length !== 1) valid = false;
        else {
            const [, bytes, config, threads] = targets[0];
            const bits = Number(bytes) * 8;
            target = {bits, config, threads};
            if (!matchesTarget(options, target, referenceTarget)) {
                valid = false;
                const why = 'Target mismatch in ' + test.binary + ', received ' + JSON.stringify(target) +
                    ', expected ' + JSON.stringify({bits: options['--bits'] || referenceTarget?.bits,
                        config: options['--config'] || referenceTarget?.config, threads: options['--threads']});
                mismatched.set(test.binary, why);
                result.error = result.error || new Error(why);
            } else if (!referenceTarget && valid) referenceTarget = target;
        }
        if (test.name === 'core') {
            const expectedThreads = options['--threads'] === 'on' ? '1' : '0';
            const markers = [...text.matchAll(/^WASM_THREADS enabled=([01])\r?$/gm)];
            const summaries = [...text.matchAll(/^SUMMARY executed=(\d+) failed=(\d+)\r?$/gm)];
            valid = valid && markers.length === 1 && markers[0][1] === expectedThreads &&
                summaries.length === 1 && Number(summaries[0][1]) === test.ids.length && Number(summaries[0][2]) === 0;
        }
        if (test.name === 'notification') valid = valid && notificationEvidence(text, result.seconds);
        if (test.name === 'core') valid = valid && steadyWindows(text, test.ids);
        if (test.ids) {
            const passed = [...text.matchAll(/^PASS id=(\d+)(?=\s|$)/gm)].map(match => Number(match[1])).sort((a, b) => a - b);
            valid = valid && (text.match(/^PASS\b/gm) || []).length === test.ids.length &&
                JSON.stringify(passed) === JSON.stringify(test.ids);
        } else {
            const expectedId = test.name === 'backlog' ? 22 : (test.name === 'pools' ? 38 : 40);
            valid = valid && (text.match(/^PASS\b/gm) || []).length === 1 &&
                new RegExp('^PASS id=' + expectedId + '(?=\\s|$)', 'm').test(text);
            valid = valid && measuredScenarios(test.name, text, result.seconds);
        }
        const record = {name: label, definition: registry.get(Number(test.args[0])), target, command, exit: result.status, error: result.error && result.error.message,
            pid: result.pid, signal: result.signal, progress44: progress,
            coreCases: test.name === 'core' ? coreOutcomes(text, test.ids, valid) : undefined,
            seconds: result.seconds || 0, valid,
            stderrSha256: crypto.createHash('sha256').update(errors).digest('hex'),
            sha256: crypto.createHash('sha256').update(raw).digest('hex')};
        results.push(record);
        save('results.json', results);
        for (const item of caseOutcomes(record)) console.log(item.status + ' ' + label);
        if (!valid) console.error((result.error?.message || 'Invalid Wasm evidence') + '; retained log: ' + stdout);
    }
    // 仅统计本次选中的用例。无进程或未看到核心用例开始的证据时单列未执行。
    const report = path.join(output, 'case-status.json');
    const summary = {batch: output, report, cases: [], executed: 0, instant: 0, stress: 0, passed: 0,
        failed: 0, invalidBatch: 0, failedOrInvalid: 0, cancelled: 0, notRun: [], retiredSkipped: 0};
    for (const result of results) {
        for (const item of caseOutcomes(result)) {
            summary.cases.push({...registry.get(item.id), status: item.status});
            if (item.status === 'NOT_RUN') {
                summary.notRun.push({id: item.id, reason: result.error || 'No start evidence'});
                continue;
            }
            ++summary.executed;
            ++summary[pressure.has(item.id) ? 'stress' : 'instant'];
            if (item.status === 'PASS') ++summary.passed;
            else if (item.status === 'INVALID_BATCH') ++summary.invalidBatch;
            else ++summary.failed;
        }
    }
    summary.stopped = results.length < cases.length;
    for (const test of cases.slice(results.length)) {
        summary.cases.push({...registry.get(Number(test.args[0])), status: 'NOT_RUN'});
        summary.notRun.push({id: Number(test.args[0]), reason: 'cancel.request'});
    }
    if (!results.length) save('results.json', results);
    summary.failedOrInvalid = summary.failed + summary.invalidBatch;
    summary.seconds = Number(process.hrtime.bigint() - batchStart) / 1e9;
    save('case-status.json', summary);
    save('current.json', {completed: results.length, planned: cases.length, report});
    const {cases: details, ...totals} = summary;
    console.log('CASE_TOTAL ' + JSON.stringify(totals));
    if (results.some(result => !result.valid)) throw new Error('One or more Wasm workloads failed');
    if (summary.stopped) process.exitCode = 3;
}

main().catch(error => { console.error('HARNESS_FAIL', error.message); process.exitCode = 1; });