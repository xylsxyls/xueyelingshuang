'use strict';
// Wasm测试允许使用宿主语言；本脚本只编译并运行SemaphoreTest的C++能力用例
const fs = require('fs');
const path = require('path');
const crypto = require('crypto');
const child = require('child_process');

/** 读取完整文件计算SHA256，失败向入口传播
@param [in] file 本次源文件或产物的路径
@return SHA256十六进制字符串
*/
function hash(file)
{
    return crypto.createHash('sha256').update(fs.readFileSync(file)).digest('hex');
}

/** 逐阶段保留身份异常，文件恢复原值不能覆盖先前观察到的错误
@param [in] files 本阶段检查的文件
@param [in] identity 初始摘要
@param [in] stage 检查阶段
@param [in,out] changes 累积变化证据
@return 本次检查是否全部匹配
*/
function checkIdentity(files, identity, stage, changes)
{
    const before = changes.length;
    for (const file of files)
    {
        try
        {
            const actual = hash(file);
            if (actual !== identity[file]) changes.push({stage, file, actual});
        }
        catch (error)
        {
            changes.push({stage, file, error: String(error)});
        }
    }
    return changes.length === before;
}

/** 保存独立日志并限制进程总时长，超时请求终止本次启动的进程树
@param [in] program 要启动的程序路径
@param [in] args 独立参数数组，不经shell拼接
@param [in] log 新日志路径，拒绝覆盖已有文件
@param [in] environment 子进程环境变量
@param [in] timeout 从调用 spawn 到观察到 close 的总预算，单位毫秒
@param [in] separate 单独保存标准错误，避免 Node 警告插入严格格式的指标行
@param [out] state 保存是否启动、限时状态、直接子进程收尾确认、超时终止进程树结果及真实退出码，供报告区分设施错误。另记录运行器返回码 code 和本次调用耗时 elapsedMs
@param [in] persist 可选进度写入函数，启动前及取得进程号后保存状态
@return Promise中的退出码，启动失败、超时或日志异常为125，主日志独占创建失败时不启动子进程
*/
function run(program, args, log, environment, timeout, separate = false, state = {}, persist)
{
    const started = process.hrtime.bigint();
    // 日志解析或产物核验可能抛出异常。返回给调用者之前先保留运行器结果和宿主耗时。
    function record(code)
    {
        state.code = code;
        state.elapsedMs = Number(process.hrtime.bigint() - started) / 1000000;
        return code;
    }
    Object.assign(state, {started: false, timedOut: false, closeObserved: false, exitCode: null, code: null, elapsedMs: null,
        signal: null, facilityError: false, timeoutMs: timeout, log, pid: null, treeStopped: null});
    if (persist) persist();
    let descriptor;
    try { descriptor = fs.openSync(log, 'wx'); }
    catch (error)
    {
        state.facilityError = true;
        console.error(String(error));
        return Promise.resolve(record(125));
    }
    return new Promise(resolve =>
    {
        let diagnostic = descriptor;
        let worker;
        let deadline;
        let timer;
        let fallback;
        let failed = false;
        let finished = false;
        function report(error)
        {
            try { fs.writeSync(descriptor, String(error) + '\n'); }
            catch (writeError) { console.error(String(writeError)); }
        }
        function finish(code)
        {
            if (finished) return;
            finished = true;
            clearTimeout(timer);
            clearTimeout(fallback);
            for (const file of new Set([descriptor, diagnostic]))
            {
                try { fs.closeSync(file); }
                catch (error) { failed = true; console.error(String(error)); }
            }
            state.facilityError = failed || code === null;
            resolve(record(state.facilityError ? 125 : code));
        }
        try
        {
            if (separate) diagnostic = fs.openSync(log + '.stderr', 'wx');
            deadline = process.hrtime.bigint() + BigInt(timeout) * 1000000n;
            worker = child.spawn(program, args, {env: environment, stdio: ['ignore', descriptor, diagnostic], windowsHide: true});
            state.started = Boolean(worker.pid);
        }
        catch (error)
        {
            failed = true;
            report(error);
            finish(125);
            return;
        }
        worker.on('error', error => { failed = true; if (!finished) report(error); });
        worker.on('close', (code, signal) =>
        {
            if (finished) return;
            state.closeObserved = true;
            if (state.started)
            {
                state.exitCode = code;
                state.signal = signal || null;
                // 事件循环停调后，close 可能先于到期定时器恢复。保留真实退出码，另判期限。
                if (process.hrtime.bigint() >= deadline)
                {
                    state.timedOut = true;
                    failed = true;
                }
            }
            finish(code);
        });
        // 毫秒定时器可能提前触发。每次只排剩余预算，已退出的进程不再按 PID 清理。
        function watch()
        {
            if (finished) return;
            const remaining = deadline - process.hrtime.bigint();
            if (remaining > 0n)
            {
                timer = setTimeout(watch, Math.ceil(Number(remaining) / 1000000));
                return;
            }
            state.timedOut = state.started;
            failed = true;
            if (worker.exitCode === null && !worker.signalCode && worker.pid)
            {
                state.treeStopped = false;
                try
                {
                    const result = child.spawnSync('taskkill.exe', ['/PID', String(worker.pid), '/T', '/F'],
                        {stdio: ['ignore', descriptor, descriptor], windowsHide: true, timeout: 15000});
                    state.treeStopped = result.status === 0 && !result.error;
                }
                catch (error) { report(error); }
                if (!state.treeStopped)
                {
                    report('Process tree cleanup was not confirmed');
                    try { worker.kill(); }
                    catch (error) { report(error); }
                }
            }
            fallback = setTimeout(() =>
            {
                report('Process cleanup was not confirmed');
                worker.unref();
                finish(125);
            }, 5000);
        }
        watch();
        if (state.started)
        {
            state.pid = worker.pid;
            // 已登记超时及关闭回调，报告写入失败也须等本轮进程收尾。
            try { if (persist) persist(); }
            catch (error) { failed = true; report(error); }
        }
    });
}

/** 核对每条完整结果行，拒绝缺失、重复、额外或失败的用例。
@param [in] text 子进程输出
@param [in] threaded 本轮是否启用 pthread
@param [in] bits 要求的模块地址位宽，32或64
@param [in] id 单项编号，省略时检查完整功能组
@param [in] diagnostics 诊断输出，只允许非结果内容
@return 是否得到该构建对应的全部预期结果
*/
function validResults(text, threaded, bits, id, diagnostics = '')
{
    if (hasConflictingResults(diagnostics)) return false;
    if (bits !== 32 && bits !== 64) return false;
    const expected = new Set([
        'PASS id=87 Wasm internal admission and large-count representation',
        'PASS id=48 Wasm main-thread rejection; count probe; IPC unsupported',
        threaded ? 'PASS id=49 Wasm pthread count/event timeout and main-loop notification result=0' : 'NOT_RUN id=49 nonpthread build',
        threaded ? 'PASS id=67 Wasm combined timeout and main-loop reply result=0' : 'NOT_RUN id=67 nonpthread build']);
    if (id !== undefined)
    {
        for (const row of expected)
        {
            if (!row.includes(' id=' + id + ' ')) expected.delete(row);
        }
        if (expected.size !== 1) return false;
    }
    // 标准输出只接受唯一的位宽行和逐项完整结果。Node 自身的警告另存标准错误。
    expected.add('WASM_BITS ' + bits + ' pthread=' + Number(threaded));
    for (const line of text.split(/\r?\n/))
    {
        if (line && !expected.delete(line)) return false;
    }
    return expected.size === 0;
}

// 单轮解析和跨进程汇总使用同一份完整的指标集合。
const benchmarkNames = ['local_signal_wait_pair', 'empty_wait_result', 'event_without_waiters', 'combined_ready_cycle'];

// 与原生校验相同，限制整数部分，避免不同的千分位舍入为同一 Number。
const durationNs = String.raw`(?:0|[1-9]\d{0,11})\.\d{3}`;
const benchmarkLine = new RegExp(String.raw`^\[BENCH\] (\w+) iterations=([1-9]\d{0,7}) ops_per_iteration=1 ` +
    `median_ns=(${durationNs}) q1_ns=(${durationNs}) q3_ns=(${durationNs}) ` +
    `samples_ns=(${durationNs}(?:,${durationNs}){8}) checksum=([a-f0-9]{16})$`);

/** 逐批复算九个样本的分位数，确认迭代次数与校验和相等
@param [in] output 单个 Node 进程的完整输出
@param [in] bits 指针位数
@param [in] threaded 是否为 pthread 构建
@return 本轮各工作负载的中位数，任何缺项或矛盾都抛出异常
*/
function readBenchmark(output, bits, threaded)
{
    const lines = output.split(/\r?\n/).filter(line => line.length !== 0);
    if (lines.length !== 6 || lines[0] !== 'WASM_BENCH bits=' + bits + ' pthread=' + Number(threaded) ||
        lines[5] !== 'case 55 returned 0')
    {
        throw new Error('Missing or conflicting Wasm benchmark identity/result');
    }
    const summary = {};
    for (const [i, name] of benchmarkNames.entries())
    {
        const match = benchmarkLine.exec(lines[i + 1]);
        if (!match || match[1] !== name)
        {
            throw new Error('Missing or malformed Wasm benchmark ' + name);
        }
        const count = Number(match[2]);
        const sorted = match[6].split(',').map(Number).sort((a, b) => a - b);
        if (count > 2 ** 26 || (count & (count - 1)) !== 0 || parseInt(match[7], 16) !== count ||
            !sorted.every(value => Number.isFinite(value) && value > 0) ||
            sorted[2] !== Number(match[4]) || sorted[4] !== Number(match[3]) || sorted[6] !== Number(match[5]))
        {
            throw new Error('Inconsistent Wasm benchmark ' + name);
        }
        summary[name] = sorted[4];
    }
    return summary;
}

/** 汇总五个已独立核验的进程，分位数按第二、第三和第四顺位计算
@param [in] rounds 每进程的四项中位数，单位为纳秒
@return 保持原始轮次不变的分项统计
*/
function summarizeBenchmark(rounds)
{
    if (rounds.length !== 5 || !Array.from(rounds).every(row => row && Object.keys(row).length === benchmarkNames.length &&
        benchmarkNames.every(name => Object.prototype.hasOwnProperty.call(row, name))))
    {
        throw new Error('Incomplete Wasm benchmark rounds');
    }
    const summary = {};
    for (const name of benchmarkNames)
    {
        const ordered = rounds.map(row => row[name]).sort((a, b) => a - b);
        if (!ordered.every(value => Number.isFinite(value) && value > 0))
        {
            throw new Error('Invalid Wasm benchmark round for ' + name);
        }
        summary[name] = {q1: ordered[1], median: ordered[2], q3: ordered[3]};
    }
    return summary;
}

/** 拒绝标准错误中混入的用例结果，允许 Node 的诊断警告
@param [in] diagnostics 本轮标准错误文本
@return 是否存在冲突结果
*/
function hasConflictingResults(diagnostics)
{
    if (/[\0\x1a]|\r(?!\n)/.test(diagnostics)) return true;
    const reserved = ['FAIL', 'INVALID', 'case', 'WASM_', '[BENCH]', 'NOT_RUN', 'PASS', 'WORKER:', 'PEER:'];
    return diagnostics.split(/\r?\n/).some(line =>
    {
        const word = line.trimStart().split(/\s/, 1)[0];
        // 这些词可以是普通诊断的开头。保留截断标记和带结果字段的畸形行检查。
        if (/^(?:PASS[A-Za-z]|case(?:[A-Za-z]|-[A-Za-z]))/.test(word) &&
            !word.includes('=') && !/\bid=|\breturned\b/.test(line))
        {
            return false;
        }
        return word.length > 0 && reserved.some(token => word.startsWith(token) || token.startsWith(word));
    });
}

/** 重用已验证的 Release 模块，每轮使用新进程，不计入功能测试时长
@param [in] folder 本构建的独占目录
@param [in] environment 目标宿主环境
@param [in] node 宿主程序
@param [in] bits 指针位数
@param [in] threaded 是否启用 pthread
@param [out] rounds 保存各轮中位数，失败时保留此前已经完成的轮次
@param [out] attempts 保存每次尝试的退出码、进程耗时、日志和验证状态
@param [in] persist 每轮验证结束后保存当前证据
@param [in] verify 核对运行产物与 Node 摘要，异常时中止本组
@return Promise，原始样本保存在独立日志
*/
async function benchmark(folder, environment, node, bits, threaded, rounds, attempts, persist, verify)
{
    for (let round = 1; round <= 5; ++round)
    {
        const log = path.join(folder, 'benchmark-' + round + '.log');
        const attempt = {round, log, code: null, valid: false};
        attempts.push(attempt);
        try
        {
            verify('benchmark-' + round + '-start');
            await run(node, [path.join(folder, 'SemaphoreTest.js'), '--cases', '55'], log, environment, 60000, true, attempt, persist);
            verify('benchmark-' + round + '-end');
            if (attempt.code !== 0 || hasConflictingResults(fs.readFileSync(log + '.stderr', 'utf8')))
            {
                throw new Error('Wasm benchmark failed, exit ' + attempt.code + ', see ' + log);
            }
            rounds.push(readBenchmark(fs.readFileSync(log, 'utf8'), bits, threaded));
            attempt.valid = true;
        }
        finally
        {
            persist();
        }
        console.log(`Release wasm${bits} pthread=${threaded} id=55 round=${round} validated`);
    }
}

/** 从同一SDK复制已有的C/C++运行库到本批私有缓存，缺少的归档仍由编译器生成
@param [in] compiler 本次使用的Emscripten安装目录
@param [in] cache 本批新建的缓存目录
*/
function seedRuntimeArchives(compiler, cache)
{
    for (const arch of ['wasm32-emscripten', 'wasm64-emscripten'])
    {
        const installed = path.join(compiler, 'cache', 'sysroot', 'lib', arch);
        if (!fs.existsSync(installed)) continue;
        const local = path.join(cache, 'sysroot', 'lib', arch);
        fs.mkdirSync(local, {recursive: true});
        for (const entry of fs.readdirSync(installed, {withFileTypes: true}))
        {
            if (entry.isFile() && /^lib(?:c(?:\+\+(?:abi)?)?|compiler_rt|dlmalloc)(?:-[\w-]+)?\.a$/.test(entry.name))
            {
                fs.copyFileSync(path.join(installed, entry.name), path.join(local, entry.name), fs.constants.COPYFILE_EXCL);
            }
        }
    }
}

/** 第一轮未启动应记为未执行，已启动的部分轮次不能冒充完整性能结果
@param [in,out] row 当前配置
@param [in] error 性能执行或校验错误
*/
function failBenchmark(row, error)
{
    const started = row.benchmarkAttempts.some(attempt => attempt.started);
    row.benchmarkStatus = started ? 'FAIL' : 'NOT_RUN';
    if (!started) row.benchmarkReason = 'first process not started';
    row.benchmarkError = String(error);
    row.run = 125;
}

/** Debug 的禁用提示只能有一条完整行，接受 LF 或 CRLF
@param [in] text 本次进程的完整标准输出
@return 仅匹配指定提示与合法行尾时为真
*/
function validDisabledOutput(text)
{
    const marker = 'NOT_RUN id=55 Release required';
    return text === marker + '\n' || text === marker + '\r\n';
}

/** 单列 Debug 对禁用基准的检查，绝不将其当成实际执行了基准
@param [in,out] row 当前 Debug 配置
@param [in] valid 是否确实收到了约定的拒绝结果
@return 检查状态，未启动时保留整批失败
*/
function finishDisabledCheck(row, valid)
{
    row.disabledBenchmark = Boolean(row.disabledAttempt.started && valid);
    if (!row.disabledBenchmark) row.run = 125;
    return !row.disabledAttempt.started ? 'NOT_RUN' : row.disabledBenchmark ? 'PASS' : 'FAIL';
}

/** 从已启动配置汇总实际用例，五个性能进程只计一次。未启动的配置不推定成功。
@param [in] rows 各配置当前进度
@param [in] measure 是否请求正式非阻塞基准
@return 每种类型的终态和进行中数量，未确认清理的进程号
*/
function progressSummary(rows, measure)
{
    const summary = {instant: {PASS: 0, FAIL: 0, NOT_RUN: 0, IN_PROGRESS: 0},
        stress: {PASS: 0, FAIL: 0, NOT_RUN: 0, IN_PROGRESS: 0},
        disabledChecks: {PASS: 0, FAIL: 0, NOT_RUN: 0, IN_PROGRESS: 0}, unconfirmed: []};
    const ids = new Set();
    for (const row of rows)
    {
        for (const item of row.cases)
        {
            ids.add(item.id);
            ++summary.instant[item.status];
        }
        if (measure) ids.add(55);
        if (measure) ++summary.stress[row.benchmarkStatus === 'RUNNING' ? 'IN_PROGRESS' : row.benchmarkStatus];
        const buildStages = Object.values(row.stages);
        const attempts = [...buildStages, ...row.cases, ...(row.benchmarkAttempts || [])];
        // Debug 只检查 55 是否按约定拒绝，不计入性能用例或性能轮数。
        if (row.configuration === 'Debug')
        {
            if (!row.disabledAttempt) ++summary.disabledChecks.NOT_RUN;
            else
            {
                attempts.push(row.disabledAttempt);
                if (row.disabledBenchmark === undefined) ++summary.disabledChecks.IN_PROGRESS;
                else if (!row.disabledAttempt.started) ++summary.disabledChecks.NOT_RUN;
                else ++summary.disabledChecks[row.disabledBenchmark ? 'PASS' : 'FAIL'];
            }
        }
        for (const attempt of attempts)
        {
            // Windows 外部终止也可能返回普通非零退出码。构建失败且未确认整棵进程树退出时，
            // 不复用可能仍被后代写入的缓存，也不按可能已经复用的旧进程号清理。
            const buildUnconfirmed = buildStages.includes(attempt) && attempt.treeStopped !== true &&
                (attempt.timedOut || (attempt.closeObserved && attempt.exitCode !== 0));
            if (attempt.started && (buildUnconfirmed || attempt.treeStopped === false || (attempt.facilityError && !attempt.closeObserved)))
            {
                summary.unconfirmed.push(attempt.pid);
            }
        }
    }
    summary.uniqueIds = ids.size;
    summary.configurationRuns = rows.reduce((count, row) => count + row.cases.length + Number(measure), 0);
    return summary;
}

/** 归档准备、执行或产物核验中断。保留实际成功项和失败原因，未启动的任务不计为失败进程
@param [in,out] rows 全部计划配置
@param [in] reason 本批中断诊断
*/
function interruptRows(rows, reason)
{
    for (const row of rows)
    {
        if (row.complete) continue;
        row.error = reason;
        if (row.run === 0) row.run = 125;
        for (const item of row.cases)
        {
            if (item.status === 'IN_PROGRESS')
            {
                item.status = item.started ? 'FAIL' : 'NOT_RUN';
                item.valid = false;
                item.reason = reason;
            }
            else if (item.reason === 'pending') item.reason = reason;
        }
        if (row.disabledAttempt && row.disabledBenchmark === undefined) finishDisabledCheck(row, false);
        if (row.benchmarkStatus === 'RUNNING') failBenchmark(row, reason);
        else if (row.benchmarkStatus === 'NOT_RUN') row.benchmarkReason = reason;
        else if (row.benchmarkStatus === 'PASS')
        {
            row.benchmarkStatus = 'FAIL';
            row.benchmarkError = reason;
        }
    }
}

/** 按独立SDK运行四个Wasm配置，并核对执行前后的全部源码和产物身份
@return Promise中的退出码，0表示全部配置通过，1表示构建、运行或身份检查失败
*/
async function main()
{
    const batchStart = process.hrtime.bigint();
    // CTest同样检查模块输出，空输出或部分完成后以0退出也判为失败。
    if (process.argv[2] === '--verify')
    {
        if (process.argv.length !== 6 || !['32', '64'].includes(process.argv[3]) ||
            !['0', '1'].includes(process.argv[4]) || !process.argv[5] || process.argv[5].startsWith('-')) return 1;
        const started = process.hrtime.bigint();
        const result = child.spawnSync(process.execPath, [...process.execArgv, process.argv[5]],
            {encoding: 'utf8', timeout: 30000, windowsHide: true});
        const elapsed = process.hrtime.bigint() - started;
        if (result.error) throw result.error;
        process.stdout.write(result.stdout);
        process.stderr.write(result.stderr);
        return elapsed < 30000000000n && result.status === 0 && validResults(result.stdout,
            process.argv[4] === '1', Number(process.argv[3]), undefined, result.stderr) ? 0 : 1;
    }
    if (process.argv.length < 3 || process.argv.length > 5 || process.argv.slice(2).some(arg => !arg || arg.startsWith('--')))
    {
        throw new Error('Usage: node run_wasm.js OUTPUT [TOOLS [NMAKE]]');
    }
    const root = path.resolve(__dirname, '../../..');
    const output = path.resolve(process.argv[2]);
    const tools = process.argv[3] || 'D:/BuildTools/WebAssembly';
    const make = process.argv[4] || 'C:/Program Files (x86)/Microsoft Visual Studio 12.0/VC/bin/amd64/nmake.exe';
    const configuration = process.env.SEMAPHORE_TEST_WASM_CONFIGURATION || 'Release';
    const measure = process.env.SEMAPHORE_TEST_WASM_BENCHMARK === '1';
    if (measure && configuration !== 'Release')
    {
        throw new Error('Benchmark requires Release');
    }
    if (configuration !== 'Release' && configuration !== 'Debug')
    {
        throw new Error('SEMAPHORE_TEST_WASM_CONFIGURATION must be Release or Debug');
    }
    const cmake = path.join(tools, 'cmake/bin/cmake.exe');
    const allowed = path.join(root, 'src/temp/Semaphore');
    const relative = path.relative(allowed, output);
    if (!relative || relative.startsWith('..') || path.isAbsolute(relative))
    {
        throw new Error('Provide a new output directory under src/temp/Semaphore');
    }
    // 最后一级独占创建，并行运行时只有一个进程可以持有本批缓存和报告。
    fs.mkdirSync(path.dirname(output), {recursive: true});
    fs.mkdirSync(output);
    const source = path.join(root, 'src/Semaphore/Semaphore/src');
    const compiler = path.join(tools, 'emsdk-3.1.74/upstream/emscripten');
    const project = path.join(__dirname, 'CMakeLists.txt');
    const fixture = path.join(__dirname, 'SemaphoreWasmTests.cpp');
    /** 每次重新枚举生产源码，避免多组构建之间新增的文件遗漏在身份记录之外
    @return 所有由生产源码目录参与构建的源文件和头文件
    */
    function sources()
    {
        return fs.readdirSync(source).filter(name => /\.(h|inl|cpp)$/i.test(name)).map(name => path.join(source, name));
    }
    const node = path.resolve(tools, 'node/node.exe');
    const host = {node, runner: process.execPath, runnerVersion: process.version};
    const identity = {};
    const rows = [];
    for (const bits of [32, 64])
    {
        for (const threaded of [false, true])
        {
            const stages = {configure: {}, library: {}, build: {}};
            const cases = [
                [48, 'Wasm主线程能力', '主线程拒绝阻塞和命名IPC，非阻塞收发的许可守恒'],
                [49, 'Wasm工作线程等待', threaded ? '主循环通知和工作线程超时正确' : '无pthread，明确跳过'],
                [67, 'Wasm组合等待', threaded ? '工作线程组合等待及主循环通知正确' : '无pthread，明确跳过'],
                [87, 'Wasm内部登记及计数表示', '等待顺序、取消及大计数切换正确']
            ].map(([id, name, expected]) => ({id, name, expected, type: 'instant',
                started: false, valid: false, status: 'NOT_RUN', reason: 'pending'}));
            const row = {bits, pthread: threaded, configuration, configured: -1, library: -1, build: -1,
                stages, run: -1, cases, complete: false, benchmarkStatus: 'NOT_RUN', benchmarkReason: 'build pending',
                benchmarkCase: {id: 55, name: '公共接口综合性能', type: 'stress',
                    expected: 'Release非阻塞子集，五进程均通过四项工作量、校验和及分位复算'}};
            rows.push(row);
        }
    }
    let batchError;
    const changes = [];
    /** 完整替换上一份进度，区分执行结束和整批通过
    @param [in] finished 是否已执行全矩阵最终身份核验
    @return 本次落盘的批次判定
    */
    function persist(finished = false)
    {
        const file = path.join(output, 'results.json');
        const summary = progressSummary(rows, measure);
        summary.elapsedMs = Number(process.hrtime.bigint() - batchStart) / 1000000;
        const changed = [...new Set(changes.map(item => item.file))];
        const complete = finished && !summary.unconfirmed.length;
        const failed = batchError !== undefined || changed.length || summary.unconfirmed.length ||
            rows.some(row => row.complete && (row.library !== 0 || row.build !== 0 || row.run !== 0));
        const result = failed ? 'FAIL' : complete ? 'PASS' : 'IN_PROGRESS';
        const report = {complete, result, purpose: 'development',
            summary, batchError, plannedConfigurations: rows.length, caseVersion: identity[fixture],
            runnerVersionSha256: identity[__filename], measure, host, rows, changed, changes, sha256: identity};
        fs.writeFileSync(file + '.tmp', JSON.stringify(report, null, 2));
        fs.renameSync(file + '.tmp', file);
        // 未确认退出的编译器可能仍在写缓存。保留未完成报告，不能继续启动共享此缓存的配置。
        if (!batchError && summary.unconfirmed.length) throw new Error('Unconfirmed process cleanup: ' + summary.unconfirmed.join(','));
        return result;
    }
    // 独占输出目录后先落盘全部用例，工具链、源码或缓存准备失败也能说明哪些项未运行。
    persist();
    try
    {
        const inputs = [__filename, fixture, path.join(__dirname, 'SemaphoreWasmTests.h'), project, ...sources()];
        const platform = path.join(root, 'src/PlatformTest/PlatformTest/src');
        for (const name of ['PlatformTest.cmake', 'PlatformTest.cpp', 'PlatformTest.h', 'PlatformTestMacro.h', 'PlatformTestAPI.h', 'PlatformTest.inl'])
        {
            inputs.push(path.join(platform, name));
        }
        host.version = child.execFileSync(node, ['--version'], {encoding: 'utf8', windowsHide: true, timeout: 10000}).trim();
        inputs.push(node);
        for (const file of inputs)
        {
            identity[file] = hash(file);
        }
        seedRuntimeArchives(compiler, path.join(output, 'cache'));
        persist();
        for (const row of rows)
        {
            const {bits, pthread: threaded, stages, cases} = row;
            const folder = path.join(output, 'wasm' + bits + (threaded ? '-pthread' : '-single'));
            fs.mkdirSync(folder, {recursive: true});
            const environment = Object.assign({}, process.env, {
                EMSDK: path.join(tools, 'emsdk-3.1.74'),
                EM_CONFIG: path.join(tools, 'emsdk-3.1.74/.emscripten'),
                EM_CACHE: path.join(output, 'cache'),
                // 首次构建标准库限制并发，避免按全部逻辑核启动编译器耗尽宿主内存。
                EMCC_CORES: process.env.EMCC_CORES || '8',
                PATH: path.join(tools, 'node') + path.delimiter + process.env.PATH
            });
            delete environment.CLOUD_WASM_SESSION;
            delete environment.CLOUD_WASM_PARENT;
            const args = ['-G', 'NMake Makefiles', '-S', __dirname, '-B', folder,
                '-DCMAKE_MAKE_PROGRAM=' + make, '-DCMAKE_BUILD_TYPE=' + configuration, '-DBIT=wasm' + bits,
                '-DCMAKE_TOOLCHAIN_FILE=' + path.join(compiler, 'cmake/Modules/Platform/Emscripten.cmake'),
                '-DSEMAPHORE_TEST_PTHREADS=' + (threaded ? 'ON' : 'OFF')];
            if (bits === 64) args.push('-DCMAKE_CXX_FLAGS=-sMEMORY64=1', '-DCMAKE_C_FLAGS=-sMEMORY64=1');
            const configured = await run(cmake, args, path.join(folder, 'configure.log'), environment, 180000, false, stages.configure, persist);
            row.configured = configured;
            const library = configured === 0 ? await run(cmake, ['--build', folder, '--target', 'Semaphore'],
                path.join(folder, 'library-build.log'), environment, 360000, false, stages.library, persist) : -1;
            row.library = library;
            const archive = path.join(folder, 'libSemaphore.a');
            const executable = path.join(folder, 'SemaphoreTest.js');
            const built = library === 0 ? await run(cmake, ['--build', folder, '--target', 'SemaphoreTest'],
                path.join(folder, 'test-build.log'), environment, 180000, false, stages.build, persist) : -1;
            row.build = built;
            // 在运行前记录实际执行产物，运行结束及全矩阵结束后都核对，避免只哈希运行后的文件。
            const artifacts = built === 0 ? [archive, executable, executable.replace(/\.js$/, '.wasm')] : [];
            const worker = executable.replace(/\.js$/, '.worker.js');
            if (built === 0 && fs.existsSync(worker)) artifacts.push(worker);
            for (const file of artifacts)
            {
                identity[file] = hash(file);
            }
            /** 每个测试进程启动前和结束后核验归档、模块、工作线程脚本和 Node
            @param [in] stage 具体用例或轮次的核验位置
            */
            function verify(stage)
            {
                if (!checkIdentity([...artifacts, node], identity, stage, changes))
                {
                    throw new Error('Wasm artifact identity mismatch at ' + stage);
                }
            }
            const reason = configured !== 0 ? 'configuration failed' : library !== 0 ? 'library build failed' :
                built !== 0 ? 'test build failed' : 'pending';
            for (const item of cases) item.reason = reason;
            row.benchmarkReason = built !== 0 ? 'build unavailable' : configuration === 'Debug' ?
                'Release required' : !measure ? 'benchmark not requested' : 'functional validation incomplete';
            persist();
            if (built === 0)
            {
                row.run = 0;
                for (const item of row.cases)
                {
                    const id = item.id;
                    const log = path.join(folder, 'case-' + id + '.log');
                    const expectedCode = !threaded && (id === 49 || id === 67) ? 77 : 0;
                    item.status = 'IN_PROGRESS';
                    delete item.reason;
                    verify('case-' + id + '-start');
                    const code = await run(node, [executable, '--cases', String(id)], log, environment, 30000, true, item, persist);
                    verify('case-' + id + '-end');
                    const valid = code === expectedCode && validResults(fs.readFileSync(log, 'utf8'), threaded, bits, id,
                        fs.readFileSync(log + '.stderr', 'utf8'));
                    const status = valid ? (code === 77 ? 'NOT_RUN' : 'PASS') : item.started ? 'FAIL' : 'NOT_RUN';
                    const why = !item.started ? 'process not started' : status === 'NOT_RUN' ? 'pthread required' :
                        item.timedOut ? 'timeout' : item.facilityError ? 'process or log failure' : valid ? undefined : 'exit or output mismatch';
                    Object.assign(item, {valid, status, reason: why});
                    console.log(`${configuration} wasm${bits} pthread=${threaded} id=${id} ${status} exit=${code} ms=${item.elapsedMs.toFixed(3)}`);
                    if (!valid) row.run = 125;
                    persist();
                }
                if (configuration === 'Debug' && row.run === 0)
                {
                    const log = path.join(folder, 'disabled-55.log');
                    verify('debug-55-start');
                    row.disabledAttempt = {log};
                    const code = await run(node, [executable, '--cases', '55'], log, environment, 30000, true, row.disabledAttempt, persist);
                    verify('debug-55-end');
                    const rejection = finishDisabledCheck(row, code === 77 &&
                        validDisabledOutput(fs.readFileSync(log, 'utf8')) &&
                        !hasConflictingResults(fs.readFileSync(log + '.stderr', 'utf8')));
                    console.log(`${configuration} wasm${bits} pthread=${threaded} id=55 disabled_check=${rejection} exit=${code}`);
                    persist();
                }
                if (measure && row.run === 0)
                {
                    row.benchmark = [];
                    try
                    {
                        delete row.benchmarkReason;
                        row.benchmarkAttempts = [];
                        row.benchmarkStatus = 'RUNNING';
                        persist();
                        await benchmark(folder, environment, node, bits, threaded, row.benchmark, row.benchmarkAttempts, persist, verify);
                        row.benchmarkSummaryNs = summarizeBenchmark(row.benchmark);
                        row.benchmarkStatus = 'PASS';
                    }
                    catch (error)
                    {
                        failBenchmark(row, error);
                    }
                }
            }
            row.complete = true;
            persist();
            console.log(JSON.stringify(row));
        }
        checkIdentity(new Set([...Object.keys(identity), ...sources()]), identity, 'final', changes);
        return persist(true) === 'PASS' ? 0 : 1;
    }
    catch (error)
    {
        batchError = String(error);
        interruptRows(rows, batchError);
        persist();
        throw error;
    }
}

module.exports = {run, checkIdentity, validResults, readBenchmark, summarizeBenchmark, progressSummary, interruptRows, failBenchmark, finishDisabledCheck, validDisabledOutput};
if (require.main === module)
{
    main().then(code => { process.exitCode = code; }).catch(error =>
    {
        console.error(error.stack);
        process.exitCode = 1;
    });
}