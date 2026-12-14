'use strict';
// 只验证Wasm宿主执行器的失败收尾；不替代Semaphore的C++能力测试
const fs = require('fs');
const path = require('path');
const vm = require('vm');
const events = require('events');
const runner = require('./run_wasm.js');

/** 核对执行器的独立预期，异常交给入口报告
@param [in] condition 必须成立的条件
@param [in] message 失败说明
*/
function check(condition, message)
{
    if (!condition)
    {
        throw new Error(message);
    }
}

/** 模拟系统拒绝清理或日志错误，不能真实制造不可终止的进程
@param [in] mode open/spawn/write/close/kill/tree 注入相应故障，signal 模拟编译器被外部终止，late 模拟定时器尚未运行时才观察到逾期成功退出
@return Promise，错误必须被转换为125并且成功打开的日志恰好关闭一次
*/
async function fault(mode)
{
    const worker = new events.EventEmitter();
    worker.pid = 123;
    worker.exitCode = null;
    worker.signalCode = null;
    let ticks = 0n;
    let unreferenced = false;
    let closed = 0;
    const messages = [];
    worker.unref = () => { unreferenced = true; };
    worker.kill = () =>
    {
        // 进程树终止失败，只有直接子进程发出关闭通知。
        if (mode === 'tree') setImmediate(() => worker.emit('close', null, 'SIGTERM'));
        return mode === 'tree';
    };
    const fakeFs = {
        openSync: () =>
        {
            if (mode === 'open') throw new Error('injected log creation failure');
            return 7;
        },
        writeSync: (descriptor, text) =>
        {
            check(descriptor === 7, 'wrong log descriptor');
            if (mode === 'write') throw new Error('injected write failure');
            messages.push(text);
        },
        closeSync: descriptor =>
        {
            check(descriptor === 7, 'wrong close descriptor');
            ++closed;
            if (mode === 'close') throw new Error('injected close failure');
        }
    };
    const fakeChild = {
        spawn: () =>
        {
            if (mode === 'spawn') throw new Error('injected spawn failure');
            if (mode !== 'kill' && mode !== 'tree') setImmediate(() =>
            {
                if (mode === 'write') worker.emit('error', new Error('injected async error'));
                if (mode === 'late')
                {
                    ticks = 1000000001n;
                    worker.exitCode = 0;
                }
                if (mode === 'signal') worker.emit('close', null, 'SIGTERM');
                else worker.emit('close', 0);
            });
            return worker;
        },
        spawnSync: () => ({status: 1})
    };
    const scope = {
        module: {exports: {}}, __dirname: __dirname,
        require: name => name === 'fs' ? fakeFs : name === 'child_process' ? fakeChild : require(name),
        console: {error: text => messages.push(text)},
        // 使用独立时钟控制回调次序。拒绝清理时推进到超时点，再推进到清理期限。
        process: {hrtime: {bigint: () => ticks}},
        setTimeout: (callback, delay) => setTimeout(() =>
        {
            if (mode === 'kill' || mode === 'tree') ticks += BigInt(delay) * 1000000n;
            callback();
        }, mode === 'kill' || (mode === 'tree' && delay === 1000) ? 5 : delay),
        clearTimeout: clearTimeout
    };
    vm.runInNewContext(fs.readFileSync(path.join(__dirname, 'run_wasm.js'), 'utf8'), scope);
    const state = {};
    const result = await scope.module.exports.run('fake', [], 'fake.log', {}, 1000, false, state);
    check(state.facilityError && state.started === (mode !== 'spawn' && mode !== 'open') &&
        state.timedOut === (mode === 'kill' || mode === 'tree' || mode === 'late') &&
        state.closeObserved === (mode === 'write' || mode === 'close' || mode === 'late' || mode === 'tree' || mode === 'signal') &&
        (mode !== 'late' || state.exitCode === 0),
        'inconsistent process record for ' + mode);
    check(result === 125 && closed === (mode === 'open' ? 0 : 1), mode + ': failure hidden or descriptor not closed exactly once');
    if (mode === 'spawn')
    {
        check(messages.length === 1 && messages[0].endsWith('\n'), 'diagnostic line is not terminated');
    }
    if (mode === 'kill' || mode === 'tree' || mode === 'late' || mode === 'signal')
    {
        check(state.treeStopped === (mode === 'late' || mode === 'signal' ? null : false), 'unexpected process tree cleanup state');
        const progress = runner.progressSummary([{stages: {configure: state},
            cases: [{id: 49, status: 'NOT_RUN'}, {id: 48, status: 'PASS'}], benchmarkStatus: 'RUNNING'}], true);
        check(progress.unconfirmed.length === 1 && progress.unconfirmed[0] === worker.pid &&
            progress.uniqueIds === 3 && progress.configurationRuns === 3 &&
            progress.instant.NOT_RUN === 1 && progress.instant.PASS === 1 && progress.stress.IN_PROGRESS === 1,
            'unconfirmed process missing from progress');
    }
    if (mode === 'kill')
    {
        check(unreferenced && messages.some(text => text.includes('cleanup was not confirmed')),
            'unconfirmed cleanup did not terminate the executor wait');
        // 迟到的退出不得二次关闭日志或覆盖失败结果
        worker.emit('close', 0);
        check(closed === 1, 'late close released the descriptor twice');
    }
}

/** 验证真实退出、启动失败、超时及受控清理失败，产物只写专属临时目录
@return Promise，所有执行器预期成立时正常完成
*/
async function main()
{
    const shared = '\nPASS id=87 Wasm internal admission and large-count representation\n' +
        'PASS id=48 Wasm main-thread rejection; count probe; IPC unsupported\n';
    const single = 'WASM_BITS 32 pthread=0' + shared + 'NOT_RUN id=49 nonpthread build\nNOT_RUN id=67 nonpthread build\n';
    const multi = 'WASM_BITS 64 pthread=1' + shared + 'PASS id=49 Wasm pthread count/event timeout and main-loop notification result=0\n' +
        'PASS id=67 Wasm combined timeout and main-loop reply result=0';
    check(runner.validResults(single, false, 32) && runner.validResults(multi, true, 64), 'complete Wasm results rejected');
    check(runner.validResults(single, false, 32, undefined, 'Node warning\n') &&
        !runner.validResults('', false, 32, undefined, single) &&
        !runner.validResults(single, false, 32, undefined, 'WASM_BITS 64 pthread=0\n') &&
        !runner.validResults(single, false, 32, undefined, 'FAILED id=87') &&
        runner.validResults(single, false, 32, undefined, 'PASSIVE mode\ncase-sensitive path\n') &&
        !runner.validResults(single, false, 32, undefined, 'PASSid=48') &&
        !runner.validResults(single, false, 32, undefined, 'case55 returned 0') &&
        !runner.validResults(single, false, 32, undefined, 'PASS: 48') &&
        runner.validResults(single, false, 32, undefined, 'Node warning\r\n') &&
        !runner.validResults(single, false, 32, undefined, 'warning\rFAIL id=49') &&
        !runner.validResults(single, false, 32, undefined, 'warning\x1aNOT_RUN id=49') &&
        !runner.validResults(single, false, 32, undefined, 'FAI id=49') &&
        !runner.validResults(single, false, 32, undefined, '  PAS id=49') &&
        !runner.validResults(single, false, 32, undefined, '[BENC') &&
        !runner.validResults(single, false, 32, undefined, 'INVALID id=87') &&
        !runner.validResults(single, false, 32, undefined, single), 'stderr result conflict');
    check(!runner.validResults(single, false, 64) && !runner.validResults(multi + '\nWASM_BITS 64', true, 64) &&
        !runner.validResults(multi.replace('PASS id=67', 'FAIL id=67'), true, 64), 'incorrect width or worker failure');
    check(!runner.validResults(multi.replace('result=0', 'result=7'), true, 64) &&
        !runner.validResults(multi.slice(0, -1), true, 64), 'inconsistent result or truncated line');
    for (const invalid of [single.replace('PASS id=48', 'BYPASS id=48'), single.replace('id=48', 'id=480'),
        single.replace('NOT_RUN id=67 nonpthread build\n', ''), single.replace('NOT_RUN id=67', 'FAIL id=67'),
        single + '\ncase 55 returned 1', single + '\n WASM_BITS 64', single + '\nWASM_BENCH bits=32 pthread=0',
        single + 'FAILED', single + 'INVALID', single + 'PAS', single + 'WASM_B', single + '\nPASS id=48', single + '\nFAIL id=87', single.replace('NOT_RUN', 'PASS')])
    {
        check(!runner.validResults(invalid, false, 32), 'incorrect Wasm results accepted');
    }
    const isolated = 'WASM_BITS 32 pthread=0\nPASS id=87 Wasm internal admission and large-count representation\n';
    check(runner.validResults(isolated, false, 32, 87) && !runner.validResults(isolated, true, 32, 87),
        'incorrect isolated worker capability');
    const only = 'WASM_BITS 32 pthread=0\nNOT_RUN id=49 nonpthread build\n';
    check(runner.validResults(only, false, 32, 49) && !runner.validResults(only, false, 32, 67) &&
        !runner.validResults(only, true, 32, 49) && !runner.validResults(single, false, 32, 48),
        'individual result selection mismatch');
    const names = ['local_signal_wait_pair', 'empty_wait_result', 'event_without_waiters', 'combined_ready_cycle'];
    const metrics = 'WASM_BENCH bits=32 pthread=1\n' + names.map(name => '[BENCH] ' + name +
        ' iterations=8 ops_per_iteration=1 median_ns=5.000 q1_ns=3.000 q3_ns=7.000' +
        ' samples_ns=9.000,8.000,7.000,6.000,5.000,4.000,3.000,2.000,1.000 checksum=0000000000000008\n').join('') +
        'case 55 returned 0\n';
    const sample = runner.readBenchmark(metrics, 32, true);
    check(sample.empty_wait_result === 5, 'valid benchmark rejected');
    const rounds = [8, 1, 7, 4, 3].map(value => Object.assign({}, sample, {empty_wait_result: value}));
    const summary = runner.summarizeBenchmark(rounds).empty_wait_result;
    check(summary.q1 === 3 && summary.median === 4 && summary.q3 === 7 && rounds[0].empty_wait_result === 8,
        'incorrect five-process benchmark summary');
    const missing = Object.assign({}, sample);
    delete missing.empty_wait_result;
    for (const incomplete of [rounds.slice(1), rounds.slice(1).concat([{}]), [{}, ...rounds.slice(1)],
        [missing, ...rounds.slice(1)], [...rounds.slice(0, 2), missing, ...rounds.slice(3)],
        [Object.assign({extra: 1}, sample), ...rounds.slice(1)]])
    {
        let rejected = false;
        try { runner.summarizeBenchmark(incomplete); }
        catch (error) { rejected = true; }
        check(rejected, 'incomplete benchmark rounds accepted');
    }
    const rounded = metrics.replace(/\d\.000/g, '9007199254740992.000').replace('median_ns=9007199254740992', 'median_ns=9007199254740993');
    for (const invalid of [rounded, metrics.replace('5.000', '05.000'), metrics.replace('9.000,', '1000000000000.000,'),
        metrics.replace('bits=32', 'bits=64'), metrics.replace('pthread=1', 'pthread=0'),
        metrics.replace('iterations=8', 'iterations=7'), metrics.replace('q1_ns=3', 'q1_ns=2'),
        metrics.replace('9.000,', ''), metrics.replace('9.000,', 'NaN,'), metrics.replace('0008\n', '0000\n'),
        metrics.replace(names[1], names[0]), metrics.replace('returned 0', 'returned 1'), metrics + 'FAIL\n'])
    {
        let rejected = false;
        try { runner.readBenchmark(invalid, 32, true); }
        catch (error) { rejected = true; }
        check(rejected, 'invalid benchmark accepted');
    }
    const allowed = path.resolve(__dirname, '../../temp/Semaphore');
    const output = path.resolve(process.argv[2] || '');
    const relative = path.relative(allowed, output);
    check(relative && !relative.startsWith('..') && !path.isAbsolute(relative), 'Use a new private temp subdirectory');
    fs.mkdirSync(path.dirname(output), {recursive: true});
    fs.mkdirSync(output);
    // 用正常的模块输出作诱饵，非规范位宽必须在启动前拒绝。
    const fixture = path.join(output, 'identity.js');
    const original = 'console.log(' + JSON.stringify(single) + ');';
    fs.writeFileSync(fixture, original);
    for (const bits of ['032', '0x20', '3.2e1'])
    {
        const log = path.join(output, 'bits-' + bits + '.log');
        const code = await runner.run(process.execPath, [path.join(__dirname, 'run_wasm.js'), '--verify',
            bits, '0', fixture], log, process.env, 5000, true);
        check(code === 1 && fs.readFileSync(log, 'utf8') === '', 'invalid bit width started a module');
    }
    const identity = {[fixture]: require('crypto').createHash('sha256').update(original).digest('hex')};
    const changes = [];
    fs.writeFileSync(fixture, original + '\n');
    check(!runner.checkIdentity([fixture], identity, 'functional', changes), 'temporary change not detected');
    fs.writeFileSync(fixture, original);
    check(runner.checkIdentity([fixture], identity, 'final', changes) && changes.length === 1 &&
        changes[0].file === fixture && changes[0].stage === 'functional', 'restored artifact erased earlier failure');
    const extra = path.join(output, 'unexpected');
    const invalid = path.join(output, 'argument.log');
    const refused = await runner.run(process.execPath, [path.join(__dirname, 'run_wasm.js'), extra,
        'tools', 'nmake', '--cases', '48'], invalid, process.env, 5000, true);
    check(refused === 1 && !fs.existsSync(extra) &&
        fs.readFileSync(invalid + '.stderr', 'utf8').includes('Usage: node run_wasm.js'), 'ignored extra matrix options');
    // 工具缺失必须保留四个配置的计划，不能留下运行中状态或只写一条控制台错误。
    const missingTools = path.join(output, 'no-tools');
    const environment = Object.assign({}, process.env, {SEMAPHORE_TEST_WASM_CONFIGURATION: 'Release',
        SEMAPHORE_TEST_WASM_BENCHMARK: '1'});
    check(await runner.run(process.execPath, [path.join(__dirname, 'run_wasm.js'), missingTools, missingTools],
        path.join(output, 'missing.log'), environment, 5000, true) === 1, 'missing toolchain was not rejected');
    const denied = JSON.parse(fs.readFileSync(path.join(missingTools, 'results.json'), 'utf8'));
    check(!denied.complete && denied.result === 'FAIL' && denied.batchError && denied.rows.length === 4 && denied.summary.instant.NOT_RUN === 16 &&
        denied.summary.stress.NOT_RUN === 4 && denied.rows.every(row => row.cases.every(item =>
            item.reason === denied.batchError && !item.started)), 'missing toolchain lost planned cases');
    // 子进程成功退出后才发现报告不可读时，不能把失败当作通过，也不能丢掉已记录的现场。
    const lost = {status: 'IN_PROGRESS'};
    const lostLog = path.join(output, 'lost.log');
    check(await runner.run(process.execPath, ['-e', 'process.exitCode=0'], lostLog, process.env, 5000, true, lost) === 0,
        'failed to prepare interrupted case');
    const elapsed = lost.elapsedMs;
    const interrupted = {configuration: 'Debug', stages: {}, run: 0, disabledAttempt: {started: true},
        cases: [{status: 'PASS'}, lost, {status: 'IN_PROGRESS', started: false}]};
    runner.interruptRows([interrupted], 'lost log');
    check(lost.status === 'FAIL' && lost.valid === false && lost.reason === 'lost log' &&
        lost.code === 0 && lost.exitCode === 0 && lost.log === lostLog && Number.isFinite(elapsed) &&
        elapsed > 0 && lost.elapsedMs === elapsed, 'lost closed process evidence after interruption');
    const stopped = runner.progressSummary([interrupted], false);
    check(interrupted.run === 125 && stopped.instant.PASS === 1 && stopped.instant.FAIL === 1 &&
        stopped.instant.NOT_RUN === 1 && stopped.instant.IN_PROGRESS === 0 && stopped.disabledChecks.FAIL === 1,
        'interrupt misclassified finished, started or unstarted cases');
    const split = path.join(output, 'separate.log');
    check(await runner.run(process.execPath, ['-e', 'console.log("result"); console.error("warning")'],
        split, process.env, 5000, true) === 0 && fs.readFileSync(split, 'utf8').trim() === 'result' &&
        fs.readFileSync(split + '.stderr', 'utf8').trim() === 'warning', 'diagnostic mixed into result');
    for (const code of [0, 19, 125])
    {
        const state = {};
        const result = await runner.run(process.execPath, ['-e', 'process.exitCode=' + code],
            path.join(output, 'exit-' + code + '.log'), process.env, 5000, false, state);
        check(result === code && state.code === code && state.elapsedMs > 0 && state.started && state.closeObserved && state.exitCode === code &&
            !state.timedOut && !state.facilityError, 'wrong real child exit code');
        // 数字退出码只说明直接子进程已退出。构建阶段不能据非零退出码继续共用缓存。
        const build = runner.progressSummary([{stages: {build: state}, cases: []}], false);
        const confirmed = runner.progressSummary([{stages: {build: {...state, treeStopped: true}}, cases: []}], false);
        check(build.unconfirmed.length === (code === 0 ? 0 : 1) &&
            (code === 0 || build.unconfirmed[0] === state.pid) && confirmed.unconfirmed.length === 0,
            'numeric build failure lost cleanup state');
    }
    const spawnFailure = {}, timeout = {};
    check(await runner.run(path.join(output, 'missing.exe'), [], path.join(output, 'spawnFailure.log'), process.env, 5000, false, spawnFailure) === 125 &&
        !spawnFailure.started && !spawnFailure.timedOut && spawnFailure.facilityError && spawnFailure.exitCode === null &&
        spawnFailure.code === 125 && spawnFailure.elapsedMs >= 0,
        'spawn failure accepted');
    check(await runner.run(process.execPath, ['-e', 'setTimeout(()=>{},60000)'],
        path.join(output, 'timeout.log'), process.env, 100, false, timeout) === 125 &&
        timeout.started && timeout.timedOut && timeout.facilityError && timeout.closeObserved &&
        timeout.code === 125 && timeout.elapsedMs >= 100, 'timeout accepted');
    const rowFixture = {cases: [{id: 48, status: 'PASS'}], stages: {}, benchmarkStatus: 'NOT_RUN'};
    for (const measure of [false, true])
    {
        const totals = runner.progressSummary([rowFixture, rowFixture], measure);
        const count = measure ? 2 : 1;
        check(totals.uniqueIds === count && totals.configurationRuns === count * 2, 'wrong Wasm ID totals');
    }
    const disabledMarker = 'NOT_RUN id=55 Release required';
    check(runner.validDisabledOutput(disabledMarker + '\n') && runner.validDisabledOutput(disabledMarker + '\r\n'),
        'valid Debug rejection line refused');
    for (const text of ['', disabledMarker, disabledMarker + '\r', disabledMarker + '\n\n', disabledMarker + ' \n',
        ' ' + disabledMarker + '\n', disabledMarker + '\n' + disabledMarker + '\n'])
    {
        check(!runner.validDisabledOutput(text), 'malformed Debug rejection line accepted');
    }
    const debug = {configuration: 'Debug', cases: [], stages: {}, benchmarkStatus: 'NOT_RUN', benchmarkReason: 'Release required'};
    for (const [started, valid, expected] of [[true, true, 'PASS'], [true, false, 'FAIL'], [false, false, 'NOT_RUN']])
    {
        const row = {...debug, disabledAttempt: {started}, run: 0};
        check(runner.finishDisabledCheck(row, valid) === expected && row.run === (valid ? 0 : 125) &&
            row.benchmarkStatus === 'NOT_RUN' && row.benchmarkReason === 'Release required' &&
            runner.progressSummary([row], false).disabledChecks[expected] === 1, 'wrong Debug row status');
    }
    const attempts = [debug, {...debug, disabledAttempt: {started: true}},
        {...debug, disabledAttempt: {started: true}, disabledBenchmark: false},
        {...debug, disabledAttempt: {started: true}, disabledBenchmark: true}];
    const disabled = runner.progressSummary(attempts, false);
    check(Object.values(disabled.disabledChecks).every(count => count === 1) &&
        disabled.disabledChecks.FAIL === 1 && disabled.disabledChecks.PASS === 1 &&
        disabled.configurationRuns === 0 && disabled.stress.FAIL === 0, 'wrong Debug rejection totals');
    const notStarted = runner.progressSummary([{...debug, disabledAttempt: {started: false}, disabledBenchmark: false}], false);
    check(notStarted.disabledChecks.NOT_RUN === 1 && notStarted.disabledChecks.FAIL === 0 &&
        notStarted.configurationRuns === 0, 'unstarted Debug check counted as an execution');
    for (const started of [false, true])
    {
        const row = {benchmarkAttempts: [{started}, {started: false}]};
        runner.failBenchmark(row, 'startup failed');
        const summary = runner.progressSummary([Object.assign(row, {cases: [], stages: {}})], true);
        check(row.run === 125 && summary.stress[started ? 'FAIL' : 'NOT_RUN'] === 1, 'wrong failure classification');
    }
    for (const mode of ['open', 'spawn', 'write', 'close', 'kill', 'tree', 'late', 'signal'])
    {
        await fault(mode);
    }
    console.log('PASS Wasm runner: exit codes, spawn failure, timeout, log failures, failed cleanup and late close');
}

main().catch(error =>
{
    console.error(error.stack);
    process.exitCode = 1;
});