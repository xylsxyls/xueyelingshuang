'use strict';

// Wasm 仅由此脚本编译和启动；用例、数据校验、故障注入均来自相同的 C++ 源码
const fs = require('fs');
const path = require('path');
const crypto = require('crypto');
const child = require('child_process');
const compile = require('./wasm_compiler');

/** 执行一个编译器或 Node 子进程，保留独占原始日志和有限超时 */
function run(program, args, directory, logName, env, timeout, report)
{
    const log = path.join(directory, logName);
    const descriptor = fs.openSync(log, 'wx');
    let result;
    const begin = Date.now();
    try
    {
        const launch = /(?:^|[\\/])em\+\+(?:\.bat)?$/i.test(program) ? compile : child.spawnSync;
        result = launch(program, args, { cwd: directory, env, timeout, windowsHide: true,
            stdio: ['ignore', descriptor, descriptor], killSignal: 'SIGKILL' });
        fs.fsyncSync(descriptor);
    }
    finally
    {
        fs.closeSync(descriptor);
    }
    const record = { program, args, log, code: result.status, error: result.error ? result.error.message : '',
        signal: result.signal, seconds: (Date.now() - begin) / 1000 };
    report.runs.push(record);
    fs.writeFileSync(path.join(report.output, 'results.json'), JSON.stringify(report, null, 2));
    process.stdout.write(logName + ' code=' + record.code + '\n');
    return result.status === 0 && !result.error && !result.signal;
}

/** 单线程负例只允许指定诊断。跳过前可能有运行库预热记录，错误编号不会进入预热。 */
function verifyNegative(log, skipped)
{
    const lines = log.split(/\r?\n/).filter(line => line.length);
    if (!skipped) return lines.length === 1 && lines[0] === 'invalid test ID; choose 1..11 or omit for all';
    return lines.pop() === 'NOT_RUN id=5 reason=single_thread_host' &&
        lines.every(line => /^RUNTIME_CONTROL round=\d+ live_allocations=\d+$/.test(line));
}

/** 检查有序且唯一的用例身份、资源行、终态及非零检查数，拒绝相互矛盾的结果 */
function verifyCase(log, id, threads = true, bits = 64)
{
    const expectedSkip = threads ? '' : ({ 10: 'parallel_boundaries', 11: 'retry_threads' }[id] || '');
    let skipped = false;
    let stage = 0;
    let smoke = 0;
    let stress = 0;
    let shared = false;
    for (const line of log.split(/\r?\n/))
    {
        if (line.includes('\0') || /^(FAIL |UNEXPECTED |MODULE_RESULT )/.test(line)) return false;
        if (line.startsWith('NOT_RUN '))
        {
            if (stage !== 1 || skipped || !expectedSkip ||
                line !== 'NOT_RUN subcase=' + expectedSkip + ' reason=single_thread_host') return false;
            skipped = true;
        }
        if (line.startsWith('BEGIN '))
        {
            if (stage !== 0 || line !== 'BEGIN id=' + id) return false;
            stage = 1;
        }
        else if (line.startsWith('SHARED_STRESS'))
        {
            if (stage !== 1 || id !== 10 || !threads || shared ||
                line !== 'SHARED_STRESS workers=4 operations=80000 errors=0 all_expired=1') return false;
            shared = true;
        }
        else if (/^(STRESS_DATA|STRESS_MAINTENANCE|STRESS )/.test(line))
        {
            if (stage !== 1 || id !== 8 || stress >= 8) return false;
            if (stress < 6)
            {
                if (line !== 'STRESS_DATA thread=' + stress +
                    ' missing=0 wrong=0 erase_failed=0 refused_changed=0 completed=10000') return false;
            }
            else if (stress === 6)
            {
                if (line !== 'STRESS_MAINTENANCE budget=0 range=0 status=0') return false;
            }
            else
            {
                const row = /^STRESS operations=60000 threads=6 collision=all capacity=(\d+) retained=0 bytes=(\d+) cas_retries=NOT_MEASURED$/.exec(line);
                if (!row || Number(row[1]) < 512 || Number(row[1]) > 2048 ||
                    !BigInt(row[2]) || BigInt(row[2]) >= (1n << BigInt(bits))) return false;
            }
            ++stress;
        }
        else if (line.startsWith('SMOKE '))
        {
            const row = /^SMOKE buckets=(\d+) pairs=10000 p50_us=([\d.eE+-]+) p95_us=([\d.eE+-]+) p99_us=([\d.eE+-]+) capacity=(\d+) retained=(\d+) bytes=(\d+) system_allocations=(\d+)$/.exec(line);
            if (id !== 9 || stage !== 1 || !row || row[1] !== ['1024', '8', '1'][smoke]) return false;
            const values = row.slice(2, 5).map(Number);
            // 容量、占用和字节数是目标端的 size_t，系统分配次数为 uint64_t。
            const counts = row.slice(5).map(BigInt);
            const limit = 1n << BigInt(bits);
            if (values.some(x => !Number.isFinite(x) || x < 0) || values[0] > values[1] || values[1] > values[2] ||
                counts[0] < counts[1] || counts[1] < 64n || counts[2] === 0n || counts[3] === 0n ||
                counts[0] >= limit || counts[2] >= limit || counts[3] >= (1n << 64n)) return false;
            ++smoke;
        }
        else if (line.startsWith('RESOURCES '))
        {
            if (stage !== 1 || line !== 'RESOURCES process_metrics=NOT_MEASURED allocation_delta=0') return false;
            stage = 2;
        }
        else if (line.startsWith('END '))
        {
            if (stage !== 2 || line !== 'END id=' + id + ' result=PASS') return false;
            stage = 3;
        }
        else if (line.startsWith('RESULT '))
        {
            if (stage !== 3 || !/^RESULT checks=[1-9]\d* failed=0$/.test(line)) return false;
            stage = 4;
        }
    }
    return stage === 4 && (id !== 10 || !threads || shared) && (id !== 8 || stress === 8) && (id !== 9 || smoke === 3) && skipped === Boolean(expectedSkip);
}

/** 组合模块的每条汇总均须通过，指定资源计数只能出现一次并为零 */
function verifyModule(log, mode, threads = true)
{
    const lines = log.split(/\r?\n/);
    if (!['epoch', 'pool', 'rewrite'].includes(mode)) return false;
    if (lines.some(line => /^(PROGRESS |FIXTURE_SELFTEST |EPOCH_FAILURE |POOL_FAILURE |REWRITE_FAILURE |REWRITE_EXCEPTION |ALIGNMENT_FAILURE |STD_CHECK_FAILED |NOT_RUN id=|BEGIN id=|RESULT |END id=|FAIL |UNEXPECTED |RESOURCES )/.test(line))) return false;
    const expected = mode === 'rewrite' ? ['pool', 'rewrite'] : [mode];
    // 每个模块的并发子项必须实际完成，或由单线程宿主明确跳过，不能互相冒充。
    // 资源记录、可选的共享存储跳过和汇总都必须归属于当前模块。
    const rows = lines.filter(line => /^(THREADS_COMPLETE|NOT_RUN |MODULE_RESULT |POOL_ALLOCATION_DELTA|REWRITE_ALLOCATION_DELTA)/.test(line));
    let index = 0;
    for (const id of expected)
    {
        if (id === 'rewrite')
        {
            for (const subcase of ['key_allocation_failure', 'string_assignment_failure'])
            {
                if (rows[index] === 'NOT_RUN subcase=' + subcase + ' reason=shared_storage') ++index;
            }
        }
        if (rows[index++] !== (threads ? 'THREADS_COMPLETE id=' + id : 'NOT_RUN subcase=' + id + '_threads reason=single_thread_host')) return false;
        if (id !== 'epoch' && rows[index++] !== id.toUpperCase() + '_ALLOCATION_DELTA 0') return false;
        const fields = /^MODULE_RESULT id=(\S+) checks=[1-9]\d* failed=0$/.exec(rows[index++]);
        if (!fields || fields[1] !== id) return false;
    }
    return index === rows.length;
}

/** 日志判定反例不启动被测库，证明失败、重复终态及缺少资源行不能误报通过 */
function selftest()
{
    const skip = 'NOT_RUN id=5 reason=single_thread_host\n';
    const invalidId = 'invalid test ID; choose 1..11 or omit for all\n';
    if (!verifyNegative('RUNTIME_CONTROL round=0 live_allocations=0\n' + skip, true) ||
        !verifyNegative(invalidId, false) || verifyNegative(skip + skip, true) || verifyNegative('FAIL error\n' + skip, true) ||
        verifyNegative(skip + 'NOT_RUN id=6 reason=single_thread_host\n', true) ||
        verifyNegative(invalidId + skip, false) || verifyNegative(invalidId + invalidId, false)) throw new Error('单线程负例自检失败');
    const valid = 'BEGIN id=1\nRESOURCES process_metrics=NOT_MEASURED allocation_delta=0\nEND id=1 result=PASS\nRESULT checks=1 failed=0\n';
    if (!verifyCase(valid, 1) || verifyCase(valid, 2)) throw new Error('用例身份自检失败');
    const rows = [1024, 8, 1].map(n => 'SMOKE buckets=' + n +
        ' pairs=10000 p50_us=0 p95_us=1 p99_us=2 capacity=128 retained=64 bytes=8192 system_allocations=2\n').join('');
    if (verifyCase(valid.replace(/id=1/g, 'id=8'), 8)) throw new Error('压力日志缺少线程明细');
    const missingShared = valid.replace(/id=1/g, 'id=10');
    const sharedCase = missingShared.replace('RESOURCES', 'SHARED_STRESS workers=4 operations=80000 errors=0 all_expired=1\nRESOURCES');
    if (verifyCase(missingShared, 10) || !verifyCase(sharedCase, 10) ||
        verifyCase(sharedCase.replace('all_expired=1', 'all_expired=0'), 10))
        throw new Error('共享值压力记录自检失败');
    const smoke = data => verifyCase(valid.replace(/id=1/g, 'id=9').replace('RESOURCES', data + 'RESOURCES'), 9);
    if (!smoke(rows) || smoke('') || smoke(rows + rows) || smoke(rows.replace('p95_us=1', 'p95_us=3')) ||
        smoke(rows.replace('bytes=8192', 'bytes=18446744073709551616')) ||
        smoke(rows.replace('capacity=128 retained=64', 'capacity=9007199254740992 retained=9007199254740993')))
        throw new Error('冒烟用例日志自检失败');
    for (const [id, subcase] of [[10, 'parallel_boundaries'], [11, 'retry_threads']])
    {
        const threaded = valid.replace(/id=1/g, 'id=' + id);
        const skip = 'NOT_RUN subcase=' + subcase + ' reason=single_thread_host\n';
        const single = threaded.replace('RESOURCES', skip + 'RESOURCES');
        if (!verifyCase(single, id, false) || verifyCase(threaded, id, false) ||
            verifyCase(single, id, true) || verifyCase(single.replace(skip, skip + skip), id, false))
            throw new Error('线程模式及跳过子项自检失败');
    }
    for (const invalid of [valid + 'NOT_RUN id=1 reason=single_thread_host\n', valid + 'FAIL business check\n',
        valid + 'UNEXPECTED exception\n', valid + 'MODULE_RESULT id=epoch checks=2 failed=0\n', valid + 'END id=1 result=FAIL\n', valid + 'RESULT checks=1 failed=0\n',
        valid.replace('process_metrics=NOT_MEASURED ', ''), valid.replace('process_metrics=NOT_MEASURED', 'process_metrics=1'),
        valid.replace('allocation_delta=0', 'allocation_delta=0 allocation_delta=1'), valid.replace('checks=1', 'checks=0'),
        valid.replace('RESOURCES process_metrics=NOT_MEASURED allocation_delta=0\n', '')])
    {
        if (verifyCase(invalid, 1)) throw new Error('错误用例日志被接受');
    }
    const module = 'THREADS_COMPLETE id=pool\nPOOL_ALLOCATION_DELTA 0\nMODULE_RESULT id=pool checks=1 failed=0\nTHREADS_COMPLETE id=rewrite\nREWRITE_ALLOCATION_DELTA 0\nMODULE_RESULT id=rewrite checks=2 failed=0\n';
    if (verifyModule(module.replace('POOL_ALLOCATION_DELTA 0\n', '') + 'POOL_ALLOCATION_DELTA 0\n', 'rewrite'))
        throw new Error('资源行顺序自检失败');
    const skippedKey = 'NOT_RUN subcase=key_allocation_failure reason=shared_storage\n';
    const skippedValue = 'NOT_RUN subcase=string_assignment_failure reason=shared_storage\n';
    const serial = module.replace(/THREADS_COMPLETE id=(\w+)/g, 'NOT_RUN subcase=$1_threads reason=single_thread_host');
    for (const threads of [true, false])
    {
        const text = threads ? module : serial;
        const mark = threads ? 'THREADS_COMPLETE id=rewrite\n' : 'NOT_RUN subcase=rewrite_threads reason=single_thread_host\n';
        const skipOrder = skipped => verifyModule(text.replace(mark, skipped + mark), 'rewrite', threads);
        if (!skipOrder(skippedKey) || !skipOrder(skippedValue) || !skipOrder(skippedKey + skippedValue) ||
            skipOrder(skippedValue + skippedKey) || skipOrder(skippedKey + skippedKey) || skipOrder(skippedValue + skippedValue) ||
            verifyModule(skippedKey + text, 'rewrite', threads) || verifyModule(text + skippedKey, 'rewrite', threads) ||
            verifyModule(text.replace(mark, mark + skippedValue), 'rewrite', threads) ||
            verifyModule('PROGRESS passed=0\n' + text, 'rewrite', threads)) throw new Error('专项归属或跳过顺序错误');
    }
    if (!verifyModule(serial, 'rewrite', false) || verifyModule(serial, 'rewrite', true) ||
        verifyModule(module, 'rewrite', false) || verifyModule('THREADS_COMPLETE id=pool\n' + module, 'rewrite', true))
        throw new Error('专项线程模式或重复标记自检失败');
    if (verifyModule('NOT_RUN subcase=retry_threads reason=single_thread_host\n' + module, 'rewrite') ||
        verifyModule('POOL_FAILURE missing payload\n' + module, 'rewrite') ||
        verifyModule(module + 'FAIL unexpected\n', 'rewrite') || verifyModule(module + 'RESULT checks=2 failed=0\n', 'rewrite') || !verifyModule(module, 'rewrite') || verifyModule(module.slice(module.indexOf('\n') + 1), 'rewrite') || verifyModule('MODULE_RESULT id=pool checks=1 failed=1\n' + module, 'rewrite') ||
        verifyModule(module + 'POOL_ALLOCATION_DELTA 1\n', 'rewrite') || verifyModule('THREADS_COMPLETE id=epoch\nMODULE_RESULT id=epoch checks=0 failed=0\n', 'epoch') ||
        verifyModule('MODULE_RESULT id=pool checks=1 failed=0\nPOOL_ALLOCATION_DELTA 0\n', 'epoch') ||
        verifyModule('THREADS_COMPLETE id=epoch\nMODULE_RESULT id=epoch checks=1 failed=0\nPOOL_ALLOCATION_DELTA 1\n', 'epoch'))
    {
        throw new Error('模块日志自检失败');
    }
    process.stdout.write('WASM_RUNNER_SELFTEST passed=1\n');
    return 0;
}

/** 校验限定输出根，隔离缓存，编译八种 Wasm 配置并检查完整用例结束证据 */
function main()
{
    if (process.argv.length !== 5 && process.argv.length !== 6)
    {
        throw new Error('用法：node run_wasm.js EMSDK NODE OUTPUT [functional|epoch|pool|rewrite]');
    }
    const selection = process.argv[5] || 'cases';
    const mode = selection === 'functional' ? 'cases' : selection;
    if (!['cases', 'epoch', 'pool', 'rewrite'].includes(mode)) throw new Error('未知模块');
    const [sdk, node, output] = process.argv.slice(2, 5).map(value => path.resolve(value));
    const root = path.resolve(__dirname, '../../temp/LockFreeHashMapTest');
    const relative = path.relative(root, output);
    if (!relative || relative.startsWith('..') || path.isAbsolute(relative) || fs.existsSync(output))
    {
        throw new Error('输出必须是 src/temp/LockFreeHashMapTest 下尚不存在的子目录');
    }
    const emscripten = path.join(sdk, 'upstream/emscripten');
    const driver = path.join(emscripten, process.platform === 'win32' ? 'em++.bat' : 'em++');
    const cacheSeed = fs.realpathSync(process.env.LOCKFREEHASHMAP_TEST_CACHE || path.join(emscripten, 'cache'));
    const cacheRelative = path.relative(cacheSeed, output);
    if (!cacheRelative || (!cacheRelative.startsWith('..') && !path.isAbsolute(cacheRelative)))
    {
        throw new Error('输出不能位于缓存种子内部');
    }
    // 磁盘受限时可复用本测试工程已有缓存，禁止借此写入共享 SDK 缓存。
    const reuseCache = process.env.LOCKFREEHASHMAP_TEST_REUSE_CACHE === '1';
    if (reuseCache)
    {
        const cacheWithinTests = path.relative(fs.realpathSync(root), cacheSeed);
        if (!cacheWithinTests || cacheWithinTests.startsWith('..') || path.isAbsolute(cacheWithinTests))
        {
            throw new Error('复用缓存必须位于本测试工程临时目录内部');
        }
    }
    fs.mkdirSync(output, { recursive: true });
    const cache = reuseCache ? cacheSeed : path.join(output, 'cache');
    if (!reuseCache) fs.cpSync(cacheSeed, cache, { recursive: true, errorOnExist: true });
    const config = path.join(output, 'emscripten.config');
    const quote = value => JSON.stringify(value.replace(/\\/g, '/'));
    fs.writeFileSync(config, 'LLVM_ROOT = ' + quote(path.join(sdk, 'upstream/bin')) + '\nBINARYEN_ROOT = ' +
        quote(path.join(sdk, 'upstream')) + '\nNODE_JS = ' + quote(node) + '\n');
    const env = { ...process.env, EM_CONFIG: config, EM_CACHE: cache };
    const library = path.resolve(__dirname, '../../LockFreeHashMap/LockFreeHashMap/src');
    const names = mode === 'cases' ? ['LockFreeHashMapTests', 'LockFreeHashMapMigration', 'LockFreeHashMapBoundaries',
        'LockFreeHashMapOptimizations', 'LockFreeHashMapRetryTests', 'LockFreeHashMapTestThread', 'LockFreeHashMapTest'] :
        mode === 'rewrite' ? ['LockFreeHashMapRewriteTests', 'LockFreeHashMapPoolTests', 'LockFreeHashMapTestThread'] :
        [mode === 'epoch' ? 'LockFreeHashMapEpochTests' : 'LockFreeHashMapPoolTests', 'LockFreeHashMapTestThread'];
    const inputs = names.map(name => path.join(__dirname, name + '.cpp'));
    if (mode !== 'pool') inputs.push(path.join(__dirname, 'LockFreeHashMapTestState.cpp'));
    const hashes = {};
    for (const directory of [__dirname, library])
    {
        for (const name of fs.readdirSync(directory))
        {
            if (/\.(h|cpp|inl|js)$/.test(name))
            {
                const file = path.join(directory, name);
                hashes[file] = crypto.createHash('sha256').update(fs.readFileSync(file)).digest('hex');
            }
        }
    }
    const report = { output, mode, selection, cacheSeed, cache, reuseCache, compiler: fs.readFileSync(path.join(emscripten, 'emscripten-version.txt'), 'utf8').trim(),
        node: child.execFileSync(node, ['--version'], { encoding: 'utf8', windowsHide: true, timeout: 10000 }).trim(),
        nodePath: node, launcherNode: process.version, hashes, runs: [], complete: false, passed: false };
    let passed = true;
    for (const bits of [32, 64])
    {
        for (const threads of [false, true])
        {
            for (const build of ['Debug', 'Release'])
            {
                const directory = path.join(output, 'wasm' + bits + '-' + (threads ? 'pthreads' : 'single') + '-' + build);
                fs.mkdirSync(directory);

                const args = ['-std=c++11', build === 'Debug' ? '-O0' : '-O2',
                    '-Wall', '-Wextra', '-Werror', '-fexceptions', '-DSTATIC_LIB',
                    '-I' + library, '-sDISABLE_EXCEPTION_CATCHING=0', '-sENVIRONMENT=node', '-sEXIT_RUNTIME=1',
                    '-sSTACK_SIZE=1048576', '-sINITIAL_MEMORY=134217728', '-sABORTING_MALLOC=0'];
                if (build === 'Debug') args.push('-g');
                if (mode === 'rewrite') args.push('-DLOCKFREEHASHMAP_POOL_NO_MAIN');
                if (bits === 64) args.push('-sMEMORY64=1');
                if (threads) args.push('-pthread', '-sPTHREAD_POOL_SIZE=16', '-sPROXY_TO_PTHREAD=1');
                else args.push('-DLOCKFREEHASHMAP_TEST_SINGLE_THREAD', '-sALLOW_MEMORY_GROWTH=1', '-sMAXIMUM_MEMORY=536870912');
                args.push(...inputs, '-o', path.join(directory, 'tests.js'));
                if (!run(driver, args, directory, 'build.log', env, 300000, report))
                {
                    passed = false;
                    continue;
                }
                if (mode === 'cases' && !threads)
                {
                    // 指定不可运行的单项必须返回跳过码；不能用预热检查数生成通过汇总。
                    const name = 'skip-5.log';
                    run(node, [path.join(directory, 'tests.js'), '5'], directory, name, env, 120000, report);
                    const skipped = report.runs[report.runs.length - 1];
                    const skippedLog = fs.readFileSync(path.join(directory, name), 'utf8');
                    skipped.verified = skipped.code === 77 && !skipped.error && !skipped.signal && verifyNegative(skippedLog, true);
                    passed = skipped.verified && passed;
                    const invalidName = 'invalid-id.log';
                    run(node, [path.join(directory, 'tests.js'), '+1'], directory, invalidName, env, 120000, report);
                    const invalid = report.runs[report.runs.length - 1];
                    const invalidLog = fs.readFileSync(path.join(directory, invalidName), 'utf8');
                    invalid.verified = invalid.code === 2 && !invalid.error && !invalid.signal &&
                        verifyNegative(invalidLog, false);
                    passed = invalid.verified && passed;
                }
                // 先瞬时后压力，单线程只剔除必须有工作线程的编号。
                const order = threads ? [1,3,4,6,9,2,5,7,8,10,11] : [1,3,4,9,2,10,11];
                for (const id of mode === 'cases' ? order : [1])
                {
                    if (selection === 'functional' && id === 9) continue;
                    const name = 'test-' + id + '.log';
                    const exited = run(node, [path.join(directory, 'tests.js'), String(id)], directory, name, env, 120000, report);
                    const log = fs.readFileSync(path.join(directory, name), 'utf8');
                    const verified = mode === 'cases' ? verifyCase(log, id, threads, bits) : verifyModule(log, mode, threads);
                    report.runs[report.runs.length - 1].verified = verified;
                    passed = exited && verified && passed;
                    fs.writeFileSync(path.join(report.output, 'results.json'), JSON.stringify(report, null, 2));
                }
            }
        }
    }
    report.changed = Object.keys(hashes).filter(file => hashes[file] !== crypto.createHash('sha256').update(fs.readFileSync(file)).digest('hex'));
    report.complete = true;
    report.passed = report.changed.length === 0 && passed;
    fs.writeFileSync(path.join(output, 'results.json'), JSON.stringify(report, null, 2));
    return report.passed ? 0 : 1;
}

try
{
    process.exitCode = process.argv.length === 3 && process.argv[2] === '--selftest' ? selftest() : main();
}
catch (error)
{
    process.stderr.write('WASM_RUNNER ' + error.message + '\n');
    process.exitCode = 2;
}