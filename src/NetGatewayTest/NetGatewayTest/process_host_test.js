'use strict';

// 测试JS进程观察器本身；使用真实管道、退出码和独立固定期望，不打开网络端口。
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const { start } = require('./NetTestProcessHost');

async function main() {
    const args = process.argv.slice(2);
    assert.equal(args.length, 1, 'Usage: process_host_test.js --output=<fresh absolute directory>');
    assert.ok(args[0].startsWith('--output='));
    const output = args[0].slice(9);
    assert.ok(path.isAbsolute(output) && !fs.existsSync(output));
    fs.mkdirSync(output, { recursive: true });
    let cancelled = false;
    const children = [];
    const results = [];
    const launch = (name, code, readiness = /PROBE_READY pid=(\d+)/) => {
        assert.ok(!cancelled, 'Suite already cancelled');
        const child = start(process.execPath, ['-e', code], name, output, readiness);
        children.push(child);
        return child;
    };
    const check = async (name, test) => {
        if (cancelled) throw new Error('Suite already cancelled');
        try { await test(); results.push({ name, state: 'PASS' }); }
        catch (error) { results.push({ name, state: 'FAIL', error: String(error.stack || error) }); }
    };
    let deadline;
    const body = async () => {
        await check('flat WeChat sample packs every asset without replacing existing output', async () => {
            const { prepareSampleProject } = require('./wx_smoke_test');
            const project = path.join(output, 'wx-project');
            fs.mkdirSync(project);
            prepareSampleProject(project);
            const app = JSON.parse(fs.readFileSync(path.join(project, 'app.json'), 'utf8'));
            assert.deepEqual(app.pages, ['pages/index/index']);
            const files = [['NetWxSampleApp.js', 'app.js'], ['NetWxSampleApp.json', 'app.json'],
                ...['js', 'json', 'wxml', 'wxss'].map(extension => ['NetWxSamplePage.' + extension, 'pages/index/index.' + extension])];
            for (const [source, destination] of files)
                assert.deepEqual(fs.readFileSync(path.join(project, destination)), fs.readFileSync(path.join(__dirname, source)));
            assert.throws(() => prepareSampleProject(project), /empty owned/);
            assert.throws(() => prepareSampleProject('relative'), /empty owned/);
        });
        await check('Account fixture imports without a repository SDK', async () => {
            const { NetAccountClient } = require('./NetAccountClient');
            assert.throws(() => new NetAccountClient(null, 101), /Matching Account protocol/);
            assert.equal(typeof require('./account_service_process_test').probePasswordRoute, 'function');
        });
        await check('Account constants follow the selected SDK and reject invalid metadata', async () => {
            const { readAccountProtocol } = require('./read_wasm');
            assert.throws(() => readAccountProtocol('relative/AccountAPI.js'), /absolute/);
            for (const [name, metadata, valid] of [
                ['sdk-a', { ACCOUNT_LOGOUT: 37, ACCOUNT_RESET_PASSWORD: 41 }, true],
                ['sdk-b', { ACCOUNT_LOGOUT: 53, ACCOUNT_RESET_PASSWORD: 59 }, true],
                ['sdk-invalid', { ACCOUNT_LOGOUT: 37, ACCOUNT_RESET_PASSWORD: '41' }, false]
            ]) {
                const sdk = path.join(output, name);
                fs.mkdirSync(sdk);
                fs.writeFileSync(path.join(sdk, 'AccountProtocol.js'), 'module.exports=' + JSON.stringify(metadata));
                const entry = path.join(sdk, 'AccountAPI.js');
                if (valid) assert.deepEqual(readAccountProtocol(entry), metadata);
                else assert.throws(() => readAccountProtocol(entry), /Invalid Account protocol/);
            }
            assert.throws(() => readAccountProtocol(path.join(output, 'missing', 'AccountAPI.js')), /Cannot find module/);
        });
        await check('desktop cleanup waits for pipe close after direct exit', async () => {
            const vm = require('node:vm');
            const { EventEmitter } = require('node:events');
            const entry = path.join(__dirname, 'desktop_gateway_process_test.js');
            const report = path.join(output, 'desktop-closed-process.json');
            const host = new EventEmitter();
            host.argv = ['node', entry, '--instant', '--gateway=' + entry, '--client-manager=' + entry,
                '--probe=' + entry, '--report=' + report];
            let release;
            const completed = new Promise(resolve => { release = resolve; });
            let cancellations = 0;
            const child = { child: { exitCode: 0, signalCode: null }, completed,
                ready: Promise.reject(new Error('fixture exited before readiness')),
                cancel() { ++cancellations; release({ code: 0, signal: null }); } };
            const modules = key => {
                if (key === './NetGatewayFixture') return { scope() {}, verify() {} };
                if (key === './local_link_gateway_process_test') return { start: () => child };
                return require(key);
            };
            const source = fs.readFileSync(entry, 'utf8').replace(/^process[.]exitCode = 125; main\(\).*$/m, '');
            const rescue = setTimeout(() => release({ code: 0, signal: null }), 1000);
            try {
                await vm.runInNewContext(source + '\nmain();', { require: modules, process: host,
                    console: { log() {} } }, { filename: entry });
            } finally { clearTimeout(rescue); }
            assert.equal(cancellations, 1);
            assert.equal(host.exitCode, 1);
            const result = JSON.parse(fs.readFileSync(report, 'utf8'));
            assert.equal(result.cases[0].state, 'FAIL');
            assert.match(result.cases[0].error, /fixture exited before readiness/);
        });
        await check('fragmented complete readiness identity', async () => {
            const process = launch('fragment', "process.stdout.write('PROBE_READY pid=12'); setTimeout(() => process.stdout.write('345\\n'), 100)");
            assert.equal((await process.ready)[1], '12345');
            assert.equal((await process.completed).code, 0);
        });
        await check('UTF8 split across pipe writes', async () => {
            const process = launch('unicode', "process.stdout.write(Buffer.from([0xe4])); setTimeout(() => process.stdout.write(Buffer.from([0xb8,0xad,10])), 50)", /中/);
            assert.equal((await process.completed).stdout, '中\n');
            await process.ready;
        });
        await check('record observer installed after child exit', async () => {
            const process = launch('late', "console.log('STATS {\"value\":123456}')", /STATS /);
            assert.equal((await process.completed).code, 0);
            assert.deepEqual(await process.record('STATS'), { value: 123456 });
        });
        await check('record split across pipe writes', async () => {
            const process = launch('split', "process.stdout.write('STATS {\"value\":12'); setTimeout(() => process.stdout.write('3456}\\n'), 50)", /STATS /);
            assert.deepEqual(await process.record('STATS'), { value: 123456 });
            assert.equal((await process.completed).code, 0);
        });
        await check('missing record and readiness rejected', async () => {
            const process = launch('missing', 'process.exitCode=7');
            assert.equal((await process.completed).code, 7);
            await assert.rejects(process.ready, /before readiness/);
            await assert.rejects(process.record('STATS'), /missing/);
        });
        await check('unterminated record rejected', async () => {
            const process = launch('unterminated', "process.stdout.write('STATS {\"value\":1}')");
            await process.completed;
            await assert.rejects(process.record('STATS'), /missing/);
        });
        await check('malformed record rejected', async () => {
            const process = launch('malformed', "console.log('STATS {wrong}')");
            await assert.rejects(process.record('STATS'), SyntaxError);
            await process.completed;
        });
        await check('duplicate record rejected', async () => {
            const process = launch('duplicate', "console.log('STATS {}\\nSTATS {}')");
            await process.completed;
            await assert.rejects(process.record('STATS'), /Duplicate/);
            // The acknowledgement makes the second record arrive after the first read resolves.
            const late = launch('late-duplicate', "console.log('STATS {}');process.once('message',()=>{console.log('STATS {}');process.disconnect();})");
            await late.record('STATS');
            late.child.send('continue');
            await assert.rejects(late.completed, /Duplicate/);
        });
        await check('spawn failure rejects all observations', async () => {
            const process = start(path.join(output, 'absent.exe'), [], 'absent', output, /READY/);
            children.push(process);
            await assert.rejects(process.completed, /ENOENT/);
            await assert.rejects(process.ready, /ENOENT/);
            await assert.rejects(process.record('STATS'), /ENOENT/);
        });
        await check('existing evidence cannot be overwritten', async () => {
            const file = path.join(output, 'occupied.json');
            fs.writeFileSync(file, 'keep');
            assert.throws(() => launch('occupied', 'process.exitCode=0'), /EEXIST/);
            assert.equal(fs.readFileSync(file, 'utf8'), 'keep');
        });
        await check('report write failure is not success', async () => {
            const process = launch('write-failure', 'setTimeout(() => process.exitCode=0, 100)');
            const file = path.join(output, 'write-failure.json');
            fs.unlinkSync(file);
            fs.mkdirSync(file);
            await assert.rejects(process.completed);
        });

        for (const fault of ['second-open', 'first-flow', 'second-flow']) await check('partial file flow releases real file handles ' + fault, async () => {
            const vm = require('node:vm');
            const fsp = require('node:fs/promises');
            const handles = [];
            let opens = 0, flows = 0;
            const owned = path.join(output, 'partial-' + fault);
            fs.mkdirSync(owned);
            const modulePath = path.join(owned, 'controlled-module.js');
            const failure = new Error('controlled ' + fault);
            const filesystem = Object.assign({}, fsp, { async open(...args) {
                if (++opens === 2 && fault === 'second-open') throw failure;
                const handle = await fsp.open(...args); handles.push(handle); return handle;
            } });
            const factory = async () => ({ NetFileTransfer: class {
                constructor(client, metadata, request, sending, host) {
                    if (++flows === (fault === 'first-flow' ? 1 : 2)) throw failure;
                    this.host = host;
                }
                cancel() { this.closed = this.host.close(); }
                wait() { return this.closed || Promise.resolve(-10); }
            } });
            const probeRequire = name => {
                if (name === 'node:fs/promises') return filesystem;
                if (name === modulePath) return factory;
                if (name === './WasmMemory') return { setModuleBits: value => value };
                if (name === './read_wasm') return { readWasm: () => Buffer.alloc(0) };
                return require(name);
            };
            const entry = path.join(__dirname, 'wasm_file_flow_host_test.js');
            const script = fs.readFileSync(entry, 'utf8').replace(/^process[.]exitCode = 125; main\(\).*$/m, '');
            const context = { require: probeRequire, process: { argv: ['node', entry, '--module=' + modulePath,
                '--report=' + path.join(owned, 'never-created.json')] }, Buffer, Uint8Array, console, setTimeout, clearTimeout };
            const operation = vm.runInNewContext(script + '\nmain();', context, { filename: entry });
            await assert.rejects(operation, error => error === failure);
            assert.equal(handles.length, fault === 'second-open' ? 1 : 2);
            for (const handle of handles) await assert.rejects(handle.read(Buffer.alloc(1), 0, 1, 0), error => error.code === 'EBADF');
            assert.equal(fs.existsSync(path.join(owned, 'never-created.json')), false);
        });

        await check('private cancellation crosses a nested Node host before exit', async () => {
            const hostPath = JSON.stringify(path.resolve(__dirname, 'NetTestProcessHost.js'));
            const destination = JSON.stringify(output);
            const leaf = "console.log('LEAF_READY'); const timer=setInterval(()=>{},1000); process.on('message', value=>{ if(value.netGatewayTestCancel){ clearInterval(timer); process.exitCode=1; process.disconnect(); }});";
            const middle = "const host=require(" + hostPath + ");process.exitCode=125;" +
                "const child=host.start(process.execPath,['-e'," + JSON.stringify(leaf) + "],'nested-leaf'," + destination + ",/^LEAF_READY$/m);" +
                "child.ready.then(()=>console.log('MIDDLE_READY'),()=>{});" +
                "child.completed.then(result=>{if(result.code===1&&!result.signal)console.log('INNER_REAPED');else process.exitCode=2;},()=>{process.exitCode=2;});";
            const script = "const assert=require('node:assert/strict'),host=require(" + hostPath + ");process.exitCode=125;" +
                "(async()=>{const child=host.start(process.execPath,['-e'," + JSON.stringify(middle) + "],'nested-middle'," + destination + ",/^MIDDLE_READY$/m);" +
                "await child.ready;process.emit('SIGTERM');const result=await child.completed;" +
                "assert.equal(result.code,1);assert.equal(result.signal,null);assert.match(result.stdout,/INNER_REAPED/);console.log('NESTED_REAPED');" +
                "})().catch(error=>{console.error(error);process.exitCode=2;});";
            const child = launch('cancel-nested', script, /^NESTED_REAPED$/m);
            const result = await child.completed;
            assert.equal(result.code, 1, result.stderr);
            assert.equal(result.signal, null);
            await child.ready;
        });
        for (const signal of ['SIGINT', 'SIGTERM']) await check('host cancellation reaps owned children ' + signal, async () => {
            const script = [
                "const assert = require('node:assert/strict');",
                "const host = require(" + JSON.stringify(path.resolve(__dirname, 'NetTestProcessHost.js')) + ");",
                "process.exitCode = 125;",
                "(async () => {",
                " const leaf = \"process.on('SIGTERM', () => {}); console.log('LEAF_READY'); setInterval(() => {}, 1000);\";",
                " const children = [0, 1].map(index => host.start(process.execPath, ['-e', leaf], " +
                    JSON.stringify(signal + '-leaf-') + " + index, " + JSON.stringify(output) + ", /^LEAF_READY$/m));",
                " await Promise.all(children.map(child => child.ready));",
                " process.emit(" + JSON.stringify(signal) + ");",
                " const results = await Promise.all(children.map(child => child.completed));",
                " assert.ok(results.every(value => value.signal || value.code !== 0));",
                " assert.throws(() => host.start(process.execPath, [], 'late', " + JSON.stringify(output) + ", /READY/), /cancelled/);",
                " assert.equal(process.exitCode, 1);",
                " console.log('CANCEL_REAPED count=' + results.length);",
                "})().catch(error => { console.error(error); process.exitCode = 2; });"
            ].join('\n');
            const child = launch('cancel-' + signal, script, /^CANCEL_REAPED count=2$/m);
            const result = await child.completed;
            assert.equal(result.code, 1, result.stderr);
            assert.equal(result.signal, null);
            await child.ready;
        });

    };
    try {
        await Promise.race([body(), new Promise((resolve, reject) => {
            deadline = setTimeout(() => reject(new Error('Process observer self-test deadline')), 30000);
        })]);
    } finally {
        cancelled = true;
        clearTimeout(deadline);
        for (const child of children) {
            child.cancel();
        }
        await Promise.all(children.map(child => child.completed.catch(() => {})));
        fs.writeFileSync(path.join(output, 'result.json'), JSON.stringify({
            pass: results.length === 21 && results.every(result => result.state === 'PASS'), results
        }, null, 2));
    }
    for (const result of results) console.log(result.state, result.name, result.error || '');
    assert.equal(results.length, 21);
    assert.ok(results.every(result => result.state === 'PASS'));
}

if (require.main === module) { process.exitCode = 125; main().then(() => { if (process.exitCode === 125) process.exitCode = 0; }).catch(error => { console.error(error.stack || error); process.exitCode = 1; }); }